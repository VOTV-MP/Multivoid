// ui/mod_settings/mod_settings_stage.cpp -- what the player's changes and the game's buttons do to the staged values
// (mod_settings_staged.cpp holds them). A change of a row's widget stages its value; the game's Apply writes everything staged
// through the rows' own writers; Back, and the screen starting again, drop it.
// See ui/mod_settings/mod_settings.h. Game thread (the watches' callbacks run on it).

#include "ui/mod_settings/mod_settings.h"

#include "mod_settings_mic_level.h"
#include "mod_settings_part.h"
#include "mod_settings_profile.h"

#include "coop/config/config.h"
#include "ue_wrap/core/log.h"

#include <string>

namespace ui::mod_settings {
namespace detail {
namespace {

// The dev red arm: a change is written where it happens, so Back has nothing to discard.
bool g_writeThrough = false;

// A row's new value: staged, or unstaged when the row holds it already (the player put it back).
void Stage(size_t i, const Entry& e, const std::string& token) {
    const std::string now = e.read();
    if (token != now) PutStaged(i, token, now);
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
        UE_LOGW("%s: the widget of %s could not be read after a change", kTag, e.row->key);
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
    for (size_t i = 0; i < n; ++i) {
        std::string token;
        if (!HasValue(entries[i]) || !StagedToken(i, token)) continue;
        if (entries[i].write(token)) ++wrote;
        else {
            ++refused;
            UE_LOGW("%s: the row %s refused '%s'", kTag, entries[i].row->key,
                    coop::config_registry::ValueForLog(entries[i].row, token).c_str());
        }
    }
    // The widgets show what the rows now hold: a name is trimmed by its writer, a slider is clamped to its range. A row whose state
    // asks for a token shows that token instead.
    bool written[kEntryCount] = {};
    for (size_t i = 0; i < n; ++i) written[i] = HasStaged(i);
    DropStage();
    for (size_t i = 0; i < n; ++i)
        if (written[i]) FillShown(i);
    part::Filled();   // the style rows may have changed: the copy button and the preview follow
    ApplyStates();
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
    profile::OnOpened();
    FillAll();
    ForgetApplied();
    ApplyStates();
    ++Ev().fillSeq;
}

}  // namespace detail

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
    // A row that is not editable now (a client's view of the host's rule) is not the drill's to save or write back.
    for (size_t i = 0; i < n; ++i)
        if (detail::HasValue(entries[i]) && detail::ScopeState(entries[i], side).enabled) out.push_back({entries[i].row, entries[i].read(), i});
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

}  // namespace ui::mod_settings
