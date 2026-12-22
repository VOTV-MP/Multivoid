// ui/settings_check_dialog.cpp -- see ui/settings_check_dialog.h.

#include "ui/settings_check_dialog.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/config/config_review.h"
#include "coop/net/blob_chunks.h"         // Fnv64, the hash of the findings told
#include "coop/session/join_progress.h"
#include "l10n/l10n.h"
#include "ue_wrap/core/log.h"
#include "ui/multiplayer_menu.h"
#include "ui/native_dialog.h"

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <string>
#include <utility>
#include <vector>

namespace ui::settings_check_dialog {
namespace {

namespace CR = coop::config_review;
namespace REG = coop::config_registry;
namespace ND = ui::native_dialog;

const std::string kTag = "settings_check";
constexpr size_t kShownFindings = 6;   // more are counted and left to the log
constexpr size_t kShownValueBytes = 60;
constexpr size_t kShownNames = 5;      // unknown keys named before the rest are counted

std::atomic<bool> g_armed{false};
bool g_checked = false;                // game thread: this run's check has run
std::atomic<uint32_t> g_checks{0};     // how many checks have run, for the drill to wait on

// What the Tidy up just pressed did, said over the findings that remain.
enum class Tidied { NotPressed, Done, NotText, ReadFailed, WriteFailed };

// One finding's sentence, and what to do about it under it when there is something to do.
struct Finding {
    std::string text;
    std::string detail;
};

// A key we retired: an update of ours, not the player's mistake, so it does not open the dialog and is not listed.
bool Retired(const CR::Row& r) { return r.type == CR::Row::Type::Unknown && !r.reason.empty(); }

// A value that leaves its setting off until the player fixes it.
bool Refused(const CR::Row& r) { return r.type == CR::Row::Type::Rejected && r.failClosed && r.overriddenBy.empty(); }

// A finding whose lines Tidy up changes.
bool Tidyable(const CR::Row& r) {
    return r.type == CR::Row::Type::DuplicateDormant || r.type == CR::Row::Type::Unknown ||
           (r.type == CR::Row::Type::Rejected && r.envVar.empty() && !r.failClosed);
}

// The findings that may open the dialog, as the short hash settings_told holds: sorted, so their order in the file does
// not matter. A value goes in as a log may show it: the row stands in multivoid.ini and a bug report copies it, and a
// short password can be guessed back from its hash. So a password changed to another wrong one is not told again.
// Empty when there is none.
std::string HashOf(const std::vector<CR::Row>& rows) {
    std::vector<std::string> lines;
    for (const CR::Row& r : rows) {
        if (Retired(r)) continue;
        const REG::Row* const row = REG::FindRow(r.key.c_str());
        std::string value = REG::ValueForLog(row, r.value);
        for (const std::string& v : r.values) value += REG::ValueForLog(row, v) + '|';
        if (r.type == CR::Row::Type::IniUnreadable) value = coop::config::IniFaultWords(r.fault);
        lines.push_back(std::to_string(static_cast<int>(r.type)) + '|' + r.key + '|' + value);
    }
    if (lines.empty()) return {};
    std::sort(lines.begin(), lines.end());
    std::string all;
    for (const std::string& line : lines) all += line + '\n';
    char hex[24];
    std::snprintf(hex, sizeof(hex), "%016llx", static_cast<unsigned long long>(coop::blob_chunks::Fnv64(
                                                    reinterpret_cast<const uint8_t*>(all.data()), all.size())));
    return hex;
}

// The row holds what was answered, and nothing once nothing is found, so the same mistake made again later is said
// again. A file that cannot be written keeps what it had, and the dialog is said again at the next launch.
void Remember(const std::string& hash) {
    if (hash == coop::config::ResolveString(REG::rows::settings_told)) return;
    if (hash.empty()) coop::config::ResetValue(REG::rows::settings_told);
    else coop::config::SetValue(REG::rows::settings_told, hash.c_str());
}

// A value as the player reads it: what a log would print of it, so a password never shows its text, without the marks
// the log's redactor finds a name or an address by (those are the player's own here). A long one is cut, so the
// sentence keeps its end.
std::string Value(const std::string& key, const std::string& value) {
    const std::string marked = REG::ValueForLog(REG::FindRow(key.c_str()), value);
    std::string out(marked.size() + 1, '\0');
    out.resize(ue_wrap::log::StripMarks(marked, out.data(), out.size()));
    if (out.size() > kShownValueBytes) {
        size_t end = kShownValueBytes;
        while (end > 0 && (static_cast<unsigned char>(out[end]) & 0xC0) == 0x80) --end;   // never inside a character
        out.resize(end);
        out += "...";
    }
    return out;
}

// Who holds a refused value: the key in the file, or the environment variable it came from.
const std::string& Holder(const CR::Row& r) { return r.envVar.empty() ? r.key : r.envVar; }

// The sentences, in the order they matter.
std::vector<Finding> Findings(const std::vector<CR::Row>& rows) {
    std::vector<Finding> out;
    char line[1024];
    for (const CR::Row& r : rows) {
        if (r.type != CR::Row::Type::IniUnreadable) continue;
        if (!r.unreadableNow)
            out.push_back({l10n::T("multivoid.ini could not be read when the game started. Restart the game to use your "
                                   "settings."), {}});
        else
            out.push_back({l10n::T("multivoid.ini could not be read, so the default settings are in use."),
                           r.fault == coop::config::IniFault::NotText
                               ? l10n::T("Save the file as UTF-8 and start the game again.")
                               : l10n::T("Close the program that holds the file and start the game again.")});
    }
    for (const CR::Row& r : rows) {
        if (!Refused(r)) continue;
        l10n::Fmt(line, sizeof(line),
                  l10n::T("%1$s is set to '%2$s', which it does not accept. What it controls stays off until you fix it."),
                  Holder(r).c_str(), Value(r.key, r.value).c_str());
        out.push_back({line, {}});
    }
    for (const CR::Row& r : rows)
        if (r.type == CR::Row::Type::IdentityNotDurable)
            out.push_back({l10n::T("Your body skin could not be saved. It will be gone after you close the game."), {}});
    for (const CR::Row& r : rows) {
        if (r.type != CR::Row::Type::DuplicateDormant || r.values.size() < 2) continue;
        const std::string first = Value(r.key, r.values[0]);
        if (r.values.size() == 2) {
            l10n::Fmt(line, sizeof(line), l10n::T("%1$s is written twice: '%2$s' and '%3$s'. Only the first one counts."),
                      r.key.c_str(), first.c_str(), Value(r.key, r.values[1]).c_str());
        } else {
            const int times = static_cast<int>(r.values.size());
            l10n::Fmt(line, sizeof(line),
                      l10n::Tn("%1$s is written %2$d times. Only the first one, '%3$s', counts.",
                               "%1$s is written %2$d times. Only the first one, '%3$s', counts.", times),
                      r.key.c_str(), times, first.c_str());
        }
        out.push_back({line, {}});
    }
    for (const CR::Row& r : rows) {
        if (r.type != CR::Row::Type::Rejected || Refused(r)) continue;
        if (!r.overriddenBy.empty())
            l10n::Fmt(line, sizeof(line),
                      l10n::T("%1$s is set to '%2$s', which it does not accept. The environment variable %3$s is in use."),
                      Holder(r).c_str(), Value(r.key, r.value).c_str(), r.overriddenBy.c_str());
        else
            l10n::Fmt(line, sizeof(line),
                      l10n::T("%1$s is set to '%2$s', which it does not accept. The default is in use."),
                      Holder(r).c_str(), Value(r.key, r.value).c_str());
        out.push_back({line, {}});
    }
    // Unknown keys in one sentence, by name alone: a value of a key nothing reads is never shown.
    std::string names;
    size_t unknown = 0;
    for (const CR::Row& r : rows) {
        if (r.type != CR::Row::Type::Unknown || Retired(r)) continue;
        if (++unknown > kShownNames) continue;
        if (!names.empty()) names += ", ";
        names += r.key;
    }
    if (unknown > kShownNames) {
        l10n::Fmt(line, sizeof(line), l10n::T("%1$s, and %2$d more"), names.c_str(),
                  static_cast<int>(unknown - kShownNames));
        names = line;
    }
    if (unknown != 0) {
        l10n::Fmt(line, sizeof(line), l10n::T("This version does not know these settings: %s."), names.c_str());
        out.push_back({line, {}});
    }
    return out;
}

void OnBack();
void OnTidy();

ND::Spec Compose(const std::vector<CR::Row>& rows, Tidied tidied) {
    ND::Spec spec;
    spec.tag = kTag;
    spec.title = l10n::T("Settings file");
    switch (tidied) {
    case Tidied::NotPressed: break;
    case Tidied::Done:       spec.body.push_back({l10n::T("multivoid.ini is tidy now."), ND::Tone::Body}); break;
    case Tidied::NotText:
        spec.body.push_back({l10n::T("multivoid.ini was not changed. Save it as UTF-8 first."), ND::Tone::Body});
        break;
    case Tidied::ReadFailed:
        spec.body.push_back(
            {l10n::T("multivoid.ini was not changed. Close the program that holds it and try again."), ND::Tone::Body});
        break;
    case Tidied::WriteFailed:
        spec.body.push_back({l10n::T("multivoid.ini was not changed: writing it failed."), ND::Tone::Body});
        break;
    }
    std::vector<Finding> found = Findings(rows);
    const size_t shown = std::min(found.size(), kShownFindings);
    for (size_t i = 0; i < shown; ++i) {
        spec.body.push_back({std::move(found[i].text), ND::Tone::Body});
        if (!found[i].detail.empty()) spec.body.push_back({std::move(found[i].detail), ND::Tone::Detail});
    }
    if (found.size() > shown) {
        const int rest = static_cast<int>(found.size() - shown);
        char line[160];
        l10n::Fmt(line, sizeof(line), l10n::Tn("%d more is in the log.", "%d more are in the log.", rest), rest);
        spec.body.push_back({line, ND::Tone::Detail});
    }
    // Tidy up is offered while it can still change a line: before it was pressed, and after a file that was held.
    const bool tidy = (tidied == Tidied::NotPressed || tidied == Tidied::ReadFailed) &&
                      std::any_of(rows.begin(), rows.end(), &Tidyable);
    if (tidy)
        spec.body.push_back({l10n::T("Tidy up turns the lines that are not in use into comments."), ND::Tone::Detail});
    ND::Button back;
    back.label = l10n::T("Back");
    back.role = ND::Role::Back;
    back.onClick = &OnBack;
    spec.buttons.push_back(std::move(back));
    if (tidy) {
        ND::Button button;
        button.label = l10n::T("Tidy up the file");
        button.role = ND::Role::Confirm;
        button.onClick = &OnTidy;
        spec.buttons.push_back(std::move(button));
    }
    spec.enterAnswers = false;   // Enter must not rewrite a file
    return spec;
}

void OnBack() {
    std::vector<CR::Row> rows;
    CR::GetSnapshot(rows);
    Remember(HashOf(rows));
}

// The file is small, so it is rewritten on the game thread, and the dialog opens again saying what came of it.
void OnTidy() {
    const CR::ReformatOutcome outcome = CR::ReformatNow();
    std::vector<CR::Row> rows;
    CR::GetSnapshot(rows);
    Tidied tidied = Tidied::Done;
    if (outcome.ok) Remember(HashOf(rows));
    else if (outcome.fault == coop::config::IniFault::NotText) tidied = Tidied::NotText;
    else if (outcome.fault == coop::config::IniFault::ReadFailed) tidied = Tidied::ReadFailed;
    else tidied = Tidied::WriteFailed;
    UE_LOGI("settings_check: Tidy up pressed -- %s", outcome.ok ? "the file was rewritten" : "the file was not changed");
    ND::Open(Compose(rows, tidied));
}

// Game thread: opens the dialog when the findings are not the ones the player last answered. A dialog a level travel
// takes is left unanswered and not opened again: the log holds every finding.
void Sync() {
    if (ND::IsOpen(kTag)) return;
    std::vector<CR::Row> rows;
    CR::GetSnapshot(rows);
    const std::string hash = HashOf(rows);
    if (hash.empty()) {
        Remember(hash);
        return;
    }
    if (hash == coop::config::ResolveString(REG::rows::settings_told)) {
        UE_LOGI("settings_check: the findings are the ones last answered -- the dialog stays closed");
        return;
    }
    UE_LOGI("settings_check: the dialog opens");
    ND::Open(Compose(rows, Tidied::NotPressed));
}

// The main menu's tick (game thread): the run's one check, once the boot sweep has run and no join covers the menu.
void OnMainMenuFrame(void* /*menu*/) {
    if (g_checked || !g_armed.load(std::memory_order_acquire) || coop::join_progress::Active()) return;
    g_checked = true;
    Sync();
    g_checks.fetch_add(1, std::memory_order_release);
}

}  // namespace

void Arm() { g_armed.store(true, std::memory_order_release); }

void Init() { coop::multiplayer_menu::mainFrame.Add(&OnMainMenuFrame); }

void DevRecheck() { g_checked = false; }

uint32_t DevChecks() { return g_checks.load(std::memory_order_acquire); }

}  // namespace ui::settings_check_dialog
