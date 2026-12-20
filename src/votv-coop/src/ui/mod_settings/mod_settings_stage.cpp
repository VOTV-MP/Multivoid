// ui/mod_settings/mod_settings_stage.cpp -- the pending values of the mod's settings rows. A change of a row's widget stages its
// value; the game's Apply writes everything staged through the rows' own writers; Back, and the screen starting again, drop it.
// See ui/mod_settings/mod_settings.h. Game thread (the watches' callbacks run on it).

#include "ui/mod_settings/mod_settings.h"

#include "mod_settings_part.h"
#include "mod_settings_profile.h"

#include "ue_wrap/core/log.h"

#include <string>

namespace ui::mod_settings {
namespace detail {
namespace {

// What each row's widget changed to and the config does not hold yet.
struct Pending {
    bool        has = false;
    std::string token;
};
Pending g_pending[kEntryCount];

// The dev red arm: a change is written where it happens, so Back has nothing to discard.
bool g_writeThrough = false;

void Drop() {
    for (Pending& p : g_pending) {
        p.has = false;
        p.token.clear();
    }
}

}  // namespace

Events& Ev() {
    static Events e;
    return e;
}

void OnChange(size_t i) {
    size_t n = 0;
    const Entry* entries = Entries(n);
    if (i >= n) return;
    const Entry& e = entries[i];
    std::string token;
    if (!WidgetToken(i, token)) {
        UE_LOGW("%s: the widget of %s could not be read after a change", kTag, e.row->key);
        return;
    }
    Events& ev = Ev();
    ev.lastRow = static_cast<int>(i);
    ++ev.changeSeq;
    if (part::Closed(i)) return;   // the gate: a closed nameplate row stages nothing, whatever its widget did
    if (g_writeThrough) {
        e.write(token);
        return;
    }
    // A value the row already holds is no change: the player put it back.
    g_pending[i].has = token != e.read();
    g_pending[i].token = g_pending[i].has ? token : std::string();
    part::Staged(i);
    if (e.link == Link::None) return;
    // One of the name colour's pair: the other follows (its widget is set; the exact text is staged, the combo is not).
    const profile::LinkAction a = profile::ColourLink(e.link, token);
    if (!a.touch) return;
    const Link want = e.link == Link::ColourPreset ? Link::ColourText : Link::ColourPreset;
    size_t partner = 0;
    while (partner < n && entries[partner].link != want) ++partner;
    if (partner >= n) return;
    FillToken(partner, a.token);
    Pending& other = g_pending[partner];
    other.has = a.stage && a.token != entries[partner].read();
    other.token = other.has ? a.token : std::string();
}

void OnApply() {
    size_t n = 0;
    const Entry* entries = Entries(n);
    int wrote = 0, refused = 0;
    for (size_t i = 0; i < n; ++i) {
        if (!g_pending[i].has) continue;
        if (entries[i].write(g_pending[i].token)) ++wrote;
        else {
            ++refused;
            UE_LOGW("%s: the row %s refused '%s'", kTag, entries[i].row->key,
                    coop::config_registry::ValueForLog(entries[i].row, g_pending[i].token).c_str());
        }
    }
    // The widgets show what the rows now hold: a name is trimmed by its writer, a slider is clamped to its range.
    for (size_t i = 0; i < n; ++i)
        if (g_pending[i].has) Fill(i);
    Drop();
    part::Filled();   // the style rows may have changed: the gate and the preview follow
    ++Ev().applySeq;
    UE_LOGI("%s: APPLY wrote %d rows, %d refused", kTag, wrote, refused);
}

void DropStage() { Drop(); }

void OnBack() {
    Drop();
    ++Ev().backSeq;
    UE_LOGI("%s: BACK dropped the staged values", kTag);
}

void OnReset() {
    size_t n = 0;
    const Entry* entries = Entries(n);
    size_t reset = 0, kept = 0;
    for (size_t i = 0; i < n; ++i) {
        if (!entries[i].reset) {   // a text row: what the player typed is theirs, and the game's Reset asks nothing
            ++kept;
            continue;
        }
        if (entries[i].reset()) ++reset;
    }
    Drop();
    FillAll();
    ++Ev().resetSeq;
    UE_LOGI("%s: RESET sent %zu rows to their defaults, %zu already were, and kept %zu rows the player chose", kTag, reset,
            n - reset - kept, kept);
}

bool StagedToken(size_t i, std::string& out) {
    if (i >= kEntryCount || !g_pending[i].has) return false;
    out = g_pending[i].token;
    return true;
}

void StageToken(size_t i, const std::string& token) {
    size_t n = 0;
    const Entry* entries = Entries(n);
    if (i >= n) return;
    Events& ev = Ev();
    ev.lastRow = static_cast<int>(i);
    ++ev.changeSeq;
    g_pending[i].has = token != entries[i].read();
    g_pending[i].token = g_pending[i].has ? token : std::string();
}

void OnOpen() {
    Drop();
    profile::OnOpened();
    FillAll();
    ++Ev().fillSeq;
}

}  // namespace detail

bool Staged(const coop::config_registry::Row* row, std::string& token, size_t nth) {
    size_t n = 0;
    const detail::Entry* entries = detail::Entries(n);
    for (size_t i = 0; i < n; ++i)
        if (entries[i].row == row && nth-- == 0) {
            if (!detail::g_pending[i].has) return false;
            token = detail::g_pending[i].token;
            return true;
        }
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
    for (size_t i = 0; i < n; ++i) out.push_back({entries[i].row, entries[i].read(), i});
    return out;
}

void Restore(const std::vector<SavedValue>& saved) {
    size_t n = 0;
    const detail::Entry* entries = detail::Entries(n);
    for (const SavedValue& s : saved)
        for (size_t i = 0; i < n; ++i)
            if (entries[i].row == s.row && (s.entry == static_cast<size_t>(-1) || s.entry == i) && entries[i].read() != s.token)
                entries[i].write(s.token);
    detail::OnOpen();
}

void DevWriteThrough(bool on) { detail::g_writeThrough = on; }

}  // namespace ui::mod_settings
