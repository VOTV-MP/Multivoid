// ui/server_settings_pane.cpp -- see ui/server_settings_pane.h.
//
// One drawer for every kind: the row's label with its desc as the (?) tooltip, a control by kind,
// a Reset button, and the note under a row that is not live. Every change is a command line
// through command_sync::Submit; no setter is called here.
//
// The pane keeps, per row, the last value text it saw and the text of its input box. When the
// row's value moves (a command's own reply, an ini edit, a session start) the box is brought to
// it, unless the person is typing in it: their text stays until they apply or leave. The box
// counts as typed in only if the row was drawn on the previous frame, so a pane closed while a
// box was active starts unfocused on reopen. A number or string row also draws its current value
// as text beside the box, so an edit the server refused or the person abandoned is never mistaken
// for the value in force.

#include "ui/server_settings_pane.h"

#include "coop/commands/command_sync.h"
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "l10n/l10n.h"
#include "ui/f1_search.h"
#include "ui/help_marker.h"
#include "ui/scale.h"

#include "imgui.h"

#include <cstddef>
#include <cstdio>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace ui::server_settings_pane {
namespace {

using ui::scale::S;
namespace CR = coop::config_registry;
namespace CFG = coop::config;

constexpr size_t kEditMax = 256;
constexpr size_t kTokenMax = 64;

// Render thread only.
struct RowState {
    std::string seen;           // the last EffectiveText this pane saw
    char edit[kEditMax] = {};   // the number or string box's text
    bool focused = false;       // the box was being typed in when last drawn
    int lastFrame = -1;         // the ImGui frame this row was last drawn on
    bool primed = false;        // `seen` and `edit` hold the row's value at least once
    bool atDefault = false;     // the value in force is the row's default: Reset would change nothing
    std::string defaultShown;   // the default as the Reset tooltip says it
};
std::unordered_map<const CR::Row*, RowState> g_state;

void SubmitLine(std::string line) { coop::command_sync::Submit(std::move(line)); }

// The search finds a row by what the registry says of it (its label and its desc, the anchor its key) and by the words a
// player would use, kept here by the row's key. A row with no entry in this list is still found by its label and desc.
struct RowWords { const char* key; const char* keywords; };
const RowWords kRowWords[] = {
    {"voice.distance_cm", "voice range distance hear proximity loud mic quiet whisper far"},
    {"chat.skin_changes", "chat line message outfit swap changes look hide everyone stop spam"},
    {"net.allow_other_builds", "version build mismatch unofficial mod join compatible"},
    {"net.max_players", "player limit cap slots seats maximum people four size full capacity"},
    {"world.backrooms", "backrooms clip noclip secret maps wall"},
    {"net.hunger_shared", "hunger food groups slower eat starving"},
    {"world.sleep_speedup", "sleep speed days time bed skip everyone control who night"},
    {"world.ragdoll_plush", "fall ragdoll plush kel fallen body faint"},
    {"world.walker_any_gaze", "walker walking mannequin statue look watch gaze freeze stop"},
    {"net.allow_player_cheats", "cheats visitors allow permission conjure spawn objects items players use"},
};

// The entries of the rows this pane draws, by the same rule Render uses to choose them.
void SearchEntries(std::vector<ui::f1_search::Entry>& out) {
    size_t count = 0;
    const CR::Row* rows = CR::Rows(count);
    for (size_t i = 0; i < count; ++i) {
        const CR::Row* row = &rows[i];
        const char* label = CR::RowLabel(row);
        if (!CR::IsServerScope(row) || label == nullptr || CR::IsCredentialKey(row->key)) continue;
        const char* keywords = nullptr;
        for (const RowWords& w : kRowWords)
            if (std::string_view(w.key) == row->key) keywords = w.keywords;
        out.push_back({"Administration", "Server settings", row->key, label, row->desc, keywords});
    }
}
const ui::f1_search::Registrar kSearchReg(&SearchEntries);

// The row's default as the text its reader would resolve (the typed default of the registry row).
std::string DefaultRaw(const CR::Row& row) {
    char buf[64];
    switch (row.kind) {
        case CR::Kind::Flag: return row.defB ? "1" : "0";
        case CR::Kind::Int: std::snprintf(buf, sizeof(buf), "%ld", row.defI); return buf;
        case CR::Kind::Float: std::snprintf(buf, sizeof(buf), "%.9g", static_cast<double>(row.defF)); return buf;
        case CR::Kind::Enum:
        case CR::Kind::String: return row.defS ? row.defS : "";
        case CR::Kind::Identity: break;
    }
    return {};
}

// Runs only when the row's value moved, so the default's text is built then and never per frame.
void Sync(RowState& st, const CR::Row& row, const std::string& now) {
    if (st.primed && now == st.seen) return;
    const bool first = !st.primed;
    st.primed = true;
    st.seen = now;
    if (first || !st.focused) std::snprintf(st.edit, sizeof(st.edit), "%s", now.c_str());
    const std::string def = CFG::ResolvedText(row, DefaultRaw(row));
    st.atDefault = CFG::ResolvedText(row, now) == def;
    if (row.kind == CR::Kind::Flag) st.defaultShown = row.defB ? l10n::Tc("f1", "On") : l10n::Tc("f1", "Off");
    else st.defaultShown = def.empty() ? l10n::T("empty") : def;
}

bool EqualNoCase(std::string_view a, std::string_view b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) {
        const char x = (a[i] >= 'A' && a[i] <= 'Z') ? static_cast<char>(a[i] + ('a' - 'A')) : a[i];
        const char y = (b[i] >= 'A' && b[i] <= 'Z') ? static_cast<char>(b[i] + ('a' - 'A')) : b[i];
        if (x != y) return false;
    }
    return true;
}

// Calls `fn(token)` for each token of an Enum row's '|'-separated list.
template <class Fn>
void ForEachToken(const char* list, Fn fn) {
    const std::string_view all(list);
    size_t pos = 0;
    while (pos <= all.size()) {
        size_t bar = all.find('|', pos);
        if (bar == std::string_view::npos) bar = all.size();
        fn(all.substr(pos, bar - pos));
        pos = bar + 1;
    }
}

// A flag draws what the reader would answer: its verdict, or the row's default for a value it
// would refuse.
void DrawFlag(const CR::Row& row, const std::string& now) {
    const int verdict = CFG::FlagVerdict(now);
    bool on = verdict > 0 ? true : verdict < 0 ? false : row.defB;
    if (ImGui::Checkbox("##value", &on)) SubmitLine(std::string("set ") + row.key + (on ? " 1" : " 0"));
}

// A number or a free string: a box and an Apply button.
void DrawTyped(const CR::Row& row, RowState& st, const std::string& now) {
    ImGui::SetNextItemWidth(S(180.0f));
    ImGui::InputText("##value", st.edit, sizeof(st.edit));
    st.focused = ImGui::IsItemActive();
    ImGui::SameLine();
    if (ImGui::SmallButton(l10n::Label(l10n::Tc("f1", "Apply"), "apply")))
        SubmitLine(std::string("set ") + row.key + " " + st.edit);
    ImGui::SameLine();
    char nowLine[kEditMax + 64];
    l10n::Fmt(nowLine, sizeof(nowLine), l10n::T("now: %s"), now.c_str());
    ImGui::TextUnformatted(nowLine);
}

// An enum: a combo of the row's tokens, the one equal to the cooked current value selected.
void DrawEnum(const CR::Row& row, const std::string& now) {
    const std::string cooked = CFG::CookValue(now);
    std::string current;
    ForEachToken(row.tokens, [&](std::string_view token) {
        if (current.empty() && EqualNoCase(token, cooked)) current = std::string(token);
    });
    ImGui::SetNextItemWidth(S(180.0f));
    if (!ImGui::BeginCombo("##value", current.c_str())) return;
    ForEachToken(row.tokens, [&](std::string_view token) {
        char text[kTokenMax];
        std::snprintf(text, sizeof(text), "%.*s", static_cast<int>(token.size()), token.data());
        const bool selected = EqualNoCase(token, cooked);
        if (ImGui::Selectable(text, selected) && !selected)
            SubmitLine(std::string("set ") + row.key + " " + text);
        if (selected) ImGui::SetItemDefaultFocus();
    });
    ImGui::EndCombo();
}

void DrawRow(const CR::Row& row, const char* label) {
    ImGui::PushID(&row);
    RowState& st = g_state[&row];
    const int frame = ImGui::GetFrameCount();
    if (st.lastFrame != frame - 1) st.focused = false;
    st.lastFrame = frame;
    const std::string now = CFG::EffectiveText(row);
    Sync(st, row, now);

    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(l10n::T(label));
    ImGui::SameLine();
    ui::help_marker::HelpMarker(row.desc);

    switch (row.kind) {
        case CR::Kind::Flag: DrawFlag(row, now); break;
        case CR::Kind::Int:
        case CR::Kind::Float:
        case CR::Kind::String: DrawTyped(row, st, now); break;
        case CR::Kind::Enum: DrawEnum(row, now); break;
        // A labelled row is never Identity: config_registry.cpp static_asserts it.
        case CR::Kind::Identity: break;
    }
    ui::f1_search::Anchor(row.key);
    ImGui::SameLine();
    // Off when the value in force already is the default, with the reason on hover: a grey button says why.
    ImGui::BeginDisabled(st.atDefault);
    if (ImGui::SmallButton(l10n::Label(l10n::Tc("f1", "Reset"), "reset")))
        SubmitLine(std::string("reset ") + row.key);
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
        char tip[kEditMax + 64];
        if (st.atDefault) std::snprintf(tip, sizeof(tip), "%s", l10n::T("Already at its default."));
        else l10n::Fmt(tip, sizeof(tip), l10n::T("Resets to %s."), st.defaultShown.c_str());
        ImGui::SetTooltip("%s", tip);
    }
    if (!CR::IsLive(&row)) ImGui::TextDisabled("%s", l10n::T("Takes effect at the next session."));
    ImGui::Spacing();
    ImGui::PopID();
}

}  // namespace

void Render() {
    size_t count = 0;
    const CR::Row* rows = CR::Rows(count);
    int drawn = 0;
    for (size_t i = 0; i < count; ++i) {
        const CR::Row* row = &rows[i];
        const char* label = CR::RowLabel(row);
        // A credential row is never drawn here: no credential is set from this pane or a command.
        if (!CR::IsServerScope(row) || label == nullptr || CR::IsCredentialKey(row->key)) continue;
        DrawRow(*row, label);
        ++drawn;
    }
    if (drawn == 0) ImGui::TextDisabled("%s", l10n::T("This server has no settings to change here."));
}

}  // namespace ui::server_settings_pane
