// ui/mod_settings/mod_settings_stage.cpp -- what the player's changes and the game's buttons do to the staged values
// (mod_settings_staged.cpp holds them). A change of a row's widget stages its value; the game's Apply writes everything staged
// through the rows' own writers, says at the page's foot which values they refused, and keeps a refused write of the Chat
// row staged; Back, and the screen starting again, drop everything.
// See ui/mod_settings/mod_settings.h. Game thread (the watches' callbacks run on it).

#include "ui/mod_settings/mod_settings.h"

#include "mod_settings_chat.h"
#include "mod_settings_mic_level.h"
#include "mod_settings_page.h"
#include "mod_settings_part.h"
#include "mod_settings_profile.h"

#include "coop/comms/chat_channels_file.h"

#include "coop/config/config.h"
#include "l10n/l10n.h"
#include "ue_wrap/core/log.h"

#include <string>

namespace ui::mod_settings {
namespace detail {
namespace {

// The dev red arm: a change is written where it happens, so Back has nothing to discard.
bool g_writeThrough = false;
// The dev red arm of the refused row's words: Apply leaves the page's foot alone.
bool g_refusedSilent = false;

// The word of the chat's choice as the page shows it, applied or not; empty with no such row.
std::string ChosenChatWord() {
    size_t n = 0;
    const Entry* entries = Entries(n);
    const size_t i = EntryNamed("chat_preset");
    return i < n ? ChosenToken(i, entries[i]) : std::string();
}

// What a row takes, for the line about a value its writer refused: said by the row itself, since the config's own words
// for a value are written for the file.
std::string Takes(const Entry& e) {
    if (e.row && e.row->kind == coop::config_registry::Kind::Int) {
        char range[192];
        l10n::Fmt(range, sizeof(range), l10n::T("it takes a whole number from %1$d to %2$d"), static_cast<int>(e.row->lo),
                  static_cast<int>(e.row->hi));
        return range;
    }
    if (e.link == Link::ColourText) return l10n::T("it takes a colour such as #FFA500");
    if (e.row == coop::config_registry::rows::net_nick.row) return l10n::T("it cannot be empty");
    return l10n::T("this value cannot be used");
}

// Adds a line to the text Apply leaves at the page's foot.
void AddLine(std::string& foot, const char* line) {
    if (!foot.empty()) foot += '\n';
    foot += line;
}

// A row's new value: staged, or unstaged when the row holds it already (the player put it back).
void Stage(size_t i, const Entry& e, const std::string& token) {
    const std::string now = e.read();
    // A held own table is a change under whatever preset is picked.
    if (token != now || chat_setting::Edited(e)) PutStaged(i, token, now);
    else DropStaged(i);
}

void StageLinked(size_t i, const std::string& token) {
    size_t n = 0;
    const Entry* entries = Entries(n);
    const Entry& e = entries[i];
    if (e.link == Link::None) return;
    // One of the name colour's pair: the other follows (its widget is set; the exact text is staged, the combo is not).
    const profile::LinkAction a = profile::ColourLink(e.link, token);
    if (!a.touch) return;
    const Link want = e.link == Link::ColourPreset ? Link::ColourText : Link::ColourPreset;
    size_t partner = 0;
    while (partner < n && entries[partner].link != want) ++partner;
    if (partner >= n) return;
    FillToken(partner, a.token);
    if (a.stage) Stage(partner, entries[partner], a.token);
    else DropStaged(partner);
}

}  // namespace

Events& Ev() {
    static Events e;
    return e;
}

void OnChange(size_t i) {
    size_t n = 0;
    const Entry* entries = Entries(n);
    if (i >= n || !HasValue(entries[i])) return;
    const Entry& e = entries[i];
    // A row that is not enabled in the state last applied stages nothing, whatever its widget's delegate did: the widget is
    // put back to what the row shows.
    if (Sec().locked[i]) {
        FillShown(i);
        return;
    }
    std::string token;
    if (!WidgetToken(i, token)) {
        UE_LOGW("%s: the widget of %s could not be read after a change", kTag, NameOf(e));
        return;
    }
    Events& ev = Ev();
    ev.lastRow = static_cast<int>(i);
    ++ev.changeSeq;
    if (g_writeThrough) {
        e.write(token);
        ApplyStates();
        return;
    }
    Stage(i, e, token);
    DescribeShown(i, token);
    part::Staged(i);   // a section whose rows follow this one applies the states
    StageLinked(i, token);
    // A row the meter's or the backup skin's rule reads moves a state, and so does a pick on a row whose value in force
    // has moved under it: its name may gain or lose "(now: ...)". No other change moves a row's state.
    if (mic_level::Reads(e.row) || profile::Reads(e.row) || !Sec().nowShown[i].empty() ||
        (HasStaged(i) && e.read() != StagedOver(i)))
        ApplyStates();
}

void OnApply() {
    size_t n = 0;
    const Entry* entries = Entries(n);
    int wrote = 0, refused = 0;
    size_t kept = kEntryCount;   // the row whose refused value stays staged, none so far
    std::string foot;            // the refused rows, a line each
    bool held = false;           // a value holds for this run only, since the file could not be written
    for (size_t i = 0; i < n; ++i) {
        std::string token;
        if (!HasValue(entries[i]) || !StagedToken(i, token)) continue;
        const Entry& e = entries[i];
        const coop::config::SetResult result = e.write(token);
        if (result != coop::config::SetResult::Refused) {
            ++wrote;
            held = held || result == coop::config::SetResult::HeldNotSaved;
            continue;
        }
        ++refused;
        const std::string shown = e.row ? coop::config_registry::ValueForLog(e.row, token) : token;
        UE_LOGW("%s: the row %s refused '%s'", kTag, NameOf(e), shown.c_str());
        if (chat_setting::KeepsRefused(e)) {   // the choice is a good one: its file could not be written
            kept = i;
            AddLine(foot, l10n::T("The chat's channels could not be saved."));
            continue;
        }
        char line[384];
        l10n::Fmt(line, sizeof(line), l10n::T("%1$s was not changed: %2$s"),
                  e.labelCtx ? l10n::Tc(e.labelCtx, e.label) : l10n::T(e.label), Takes(e).c_str());
        AddLine(foot, line);
    }
    if (held) AddLine(foot, l10n::T("These settings hold until you close the game: the settings file could not be written."));
    // The widgets show what the rows now hold: a name is trimmed by its writer, a slider is clamped to its range. A row whose state
    // asks for a token shows that token instead.
    bool written[kEntryCount] = {};
    for (size_t i = 0; i < n; ++i) written[i] = i != kept && HasStaged(i);
    DropStageBut(kept);
    for (size_t i = 0; i < n; ++i)
        if (written[i]) FillShown(i);
    part::Filled();   // the style rows may have changed: the copy button and the preview follow
    ApplyStates();
    // An Apply of ours says what it came to; with nothing refused or unsaved the foot goes back to the game's own sentence.
    if (wrote + refused > 0 && !g_refusedSilent) page::Describe(foot);
    ++Ev().applySeq;
    UE_LOGI("%s: APPLY wrote %d rows, %d refused", kTag, wrote, refused);
}

void OnBack() {
    DropStage();
    ApplyStates();
    ++Ev().backSeq;
    UE_LOGI("%s: BACK dropped the staged values", kTag);
}

void OnReset() {
    size_t n = 0;
    const Entry* entries = Entries(n);
    size_t reset = 0, kept = 0, valued = 0;
    for (size_t i = 0; i < n; ++i) {
        if (!HasValue(entries[i])) continue;   // nothing to reset
        ++valued;
        if (!entries[i].reset) {   // the player's own, or the host's rule: the game's Reset asks nothing
            ++kept;
            continue;
        }
        if (entries[i].reset()) ++reset;
    }
    DropStage();
    FillAll();
    ForgetApplied();
    ApplyStates();
    ++Ev().resetSeq;
    UE_LOGI("%s: RESET sent %zu rows to their defaults, %zu already were, and left %zu rows alone (the player's own text, and the host's rules)", kTag, reset,
            valued - reset - kept, kept);
}

void StageToken(size_t i, const std::string& token) {
    size_t n = 0;
    const Entry* entries = Entries(n);
    if (i >= n || !HasValue(entries[i])) return;
    Events& ev = Ev();
    ev.lastRow = static_cast<int>(i);
    ++ev.changeSeq;
    Stage(i, entries[i], token);
    // What the staged value changes in other rows' states (the Custom rows follow the style) is applied now.
    ApplyStates();
}

void OnOpen() {
    DropStage();
    chat_setting::Attach({&ChosenChatWord, &StageOwnChannels});
    profile::OnOpened();
    FillAll();
    ForgetApplied();
    ApplyStates();
    ++Ev().fillSeq;
}

}  // namespace detail

void StageOwnChannels(const coop::chat_channels::Table& table) {
    const size_t i = detail::EntryNamed("chat_preset");
    if (i >= detail::kEntryCount) return;
    detail::chat_setting::Hold(table);
    detail::StageToken(i, coop::chat_channels_file::WordOfPreset(coop::chat_channels::Preset::Own));
    detail::FillShown(i);
}

bool DevPickNamed(const char* ident, const std::string& token) {
    const size_t i = detail::EntryNamed(ident);
    if (i >= detail::kEntryCount) return false;
    detail::FillToken(i, token);
    detail::OnChange(i);
    return true;
}

bool NamedStagedToken(const char* ident, std::string& token) {
    const size_t i = detail::EntryNamed(ident);
    return i < detail::kEntryCount && detail::StagedToken(i, token);
}

bool NamedWidgetValue(const char* ident, std::string& token) {
    const size_t i = detail::EntryNamed(ident);
    return i < detail::kEntryCount && detail::WidgetToken(i, token);
}

bool Staged(const coop::config_registry::Row* row, std::string& token, size_t nth) {
    size_t n = 0;
    const detail::Entry* entries = detail::Entries(n);
    for (size_t i = 0; i < n; ++i)
        if (entries[i].row == row && nth-- == 0) return detail::StagedToken(i, token);
    return false;
}

Counts Seen() {
    const detail::Events& ev = detail::Ev();
    Counts c;
    c.start = ev.startSeq;
    c.change = ev.changeSeq;
    c.apply = ev.applySeq;
    c.back = ev.backSeq;
    c.reset = ev.resetSeq;
    c.fill = ev.fillSeq;
    c.skinWrites = detail::profile::SkinWrites();
    if (ev.lastRow >= 0) {
        size_t n = 0;
        const detail::Entry* entries = detail::Entries(n);
        if (static_cast<size_t>(ev.lastRow) < n) c.lastChanged = entries[ev.lastRow].row;
    }
    return c;
}

std::vector<SavedValue> Snapshot() {
    size_t n = 0;
    const detail::Entry* entries = detail::Entries(n);
    std::vector<SavedValue> out;
    out.reserve(n);
    const coop::config::SessionSide side = coop::config::SessionLayerSide();
    // A row that is not editable now (a client's view of the host's rule) is not the drill's to save or write back, and
    // a rule kept outside the config is saved by the drill that moves it.
    for (size_t i = 0; i < n; ++i)
        if (detail::HasValue(entries[i]) && entries[i].row && detail::ScopeState(entries[i], side).enabled)
            out.push_back({entries[i].row, entries[i].read(), i});
    return out;
}

void Restore(const std::vector<SavedValue>& saved) {
    size_t n = 0;
    const detail::Entry* entries = detail::Entries(n);
    const coop::config::SessionSide side = coop::config::SessionLayerSide();
    for (const SavedValue& s : saved)
        for (size_t i = 0; i < n; ++i)
            if (detail::HasValue(entries[i]) && entries[i].row == s.row && (s.entry == static_cast<size_t>(-1) || s.entry == i) &&
                detail::ScopeState(entries[i], side).enabled && entries[i].read() != s.token)
                entries[i].write(s.token);
    detail::OnOpen();
}

void DevWriteThrough(bool on) { detail::g_writeThrough = on; }

void DevRefusedSilent(bool on) { detail::g_refusedSilent = on; }

}  // namespace ui::mod_settings
