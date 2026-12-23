// ui/dev_menu.cpp -- see ui/dev_menu.h.

#include "ui/dev_menu.h"
#include "ui/dev_panes.h"

#include "l10n/l10n.h"

#include "coop/dev/dev_gate.h"
#include "coop/session/local_grants.h"
#include "coop/config/config.h"
#include "ui/overlay_backend.h"  // Kind() -- the "Graphics API" line
#include "ui/help_marker.h"
#include "ui/status_label.h"
#include "ui/palette.h"
#include "ui/scale.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "imgui.h"

namespace ui::dev_menu {
namespace {

using ui::scale::S;

// A sub-category draws its panes in order: each function draws its own ImGui widgets, so a pane can be a
// button, a checkbox reflecting live state, a slider, etc.
struct Sub  { const char* name; std::vector<void (*)()> panes; };
struct Cat  { const char* name; std::vector<Sub> subs; };

// ---- the strict nested taxonomy ----------------------------------------------
// Every entry is a developer's and its name is English. The name is the selection key RequestSelect
// compares and the widget's id. There is no catch-all category, per the folder-concept rule.
const std::vector<Cat>& Tree() {
    static const std::vector<Cat> kTree = {
        { "Diagnostics", {
            { "Vitals", { &ui::dev_panes::RenderStaminaLow } },
            { "HUD",    { &ui::dev_panes::RenderObjectOverlay, &ui::dev_panes::RenderRagdollBones } },
        } },
    };
    return kTree;
}

const Cat* g_selCat = nullptr;
const Sub* g_selSub = nullptr;

// A pane asked for by name (RequestSelect), taken by the next Render. The names are written before
// the flag, and read only after it is seen set.
std::string       g_wantCat, g_wantSub;
std::atomic<bool> g_wantSelect{false};
// The pane the render thread last drew, as ONE value -- (category index + 1) << 16 | (sub index + 1),
// 0 before any -- stored after the pane's draw, so a reader on another thread that sees it knows that
// frame's text was looked up.
std::atomic<uint32_t> g_drawn{0};

// What the tree shows for an entry: its name with "(dev)" after it, so the word carries the mark and the
// violet only repeats it (palette kDevText).
const char* Name(const char* name) {
    // Two buffers in turn: the content header asks for a category's and a sub's name in one call.
    static thread_local char buf[2][96];
    static thread_local int next = 0;
    char* out = buf[next];
    next ^= 1;
    std::snprintf(out, sizeof(buf[0]), "%s (dev)", name);
    return out;
}

// The line a developer tool's controls sit under: the word, in violet, and why a player never sees it.
void DevToolLine() {
    ui::status_label::StatusLabel(ui::status_label::Status::Dev, "Developer tool");
    ImGui::SameLine();
    ui::help_marker::HelpMarker("Shown because the dev keys are on (the devkeys setting in multivoid.ini). A player "
                                "never sees it: it is for testing the mod, and it may change the game in ways normal "
                                "play does not.");
}

// The tree: category bars with their subs under them.
void DrawNavTree(const std::vector<Cat>& tree) {
    bool firstCat = true;
    for (const auto& cat : tree) {
        if (!firstCat) ImGui::Spacing();
        firstCat = false;
        ImGui::PushStyleColor(ImGuiCol_Header,        ui::palette::kDevBar);
        ImGui::PushStyleColor(ImGuiCol_HeaderHovered, ui::palette::kDevBarHover);
        ImGui::PushStyleColor(ImGuiCol_HeaderActive,  ui::palette::kDevBarActive);
        ImGui::PushStyleColor(ImGuiCol_Text,          ui::palette::kDevText);
        ImGui::PushID(&cat);   // two entries may share a name (a category and a sub), never an id
        const bool open = ImGui::TreeNodeEx(l10n::Label(Name(cat.name), cat.name),
            ImGuiTreeNodeFlags_Framed | ImGuiTreeNodeFlags_DefaultOpen |
            ImGuiTreeNodeFlags_SpanAvailWidth | ImGuiTreeNodeFlags_NoTreePushOnOpen);
        ImGui::PopID();
        ImGui::PopStyleColor(4);
        if (!open) continue;
        ImGui::Indent(S(14.0f));
        for (const auto& sub : cat.subs) {
            const bool selected = (g_selSub == &sub);
            ImGui::PushID(&sub);
            ImGui::PushStyleColor(ImGuiCol_Text, ui::palette::kDevText);
            if (ImGui::Selectable(l10n::Label(Name(sub.name), sub.name), selected)) {
                g_selCat = &cat;
                g_selSub = &sub;
            }
            ImGui::PopStyleColor();
            ImGui::PopID();
        }
        ImGui::Unindent(S(14.0f));
    }
}

// Dev switch, read ONCE at boot by Init() (off the render thread). DevMode false: the tree is empty.
bool g_devMode = false;

// The window's size and place. A size authored with S() is a snapshot of the scale at that instant, and the scale
// moves after the first frame (the viewport settles, the interface size row), so the window is refitted whenever the
// scale or the display changes, and never otherwise: a window the player moves or resizes is left alone.
// A window the player has not resized is refitted to its default: the authored size times the scale, or a share of
// the display when that is bigger (the authored pixels are 1080p ones, and a smaller display must not shrink the
// window below what it showed before the refit existed). A window the player resized keeps its proportion to the
// scale. Either size is clamped into the usable rectangle: a margin on every side and the top clear of the game's
// hotbar row. The place moves only when the clamp moves it. Render thread only.
constexpr float kFirstPos = 60.0f;       // ImGui's own place for a new window
constexpr float kDisplayShare = 0.80f;   // the default window's share of the display, each way
constexpr float kHotbarShare = 0.075f;   // the top of the display the hotbar row takes
ImVec2 g_winPos(kFirstPos, kFirstPos);
ImVec2 g_winSize(0.0f, 0.0f);
ImVec2 g_setSize(0.0f, 0.0f);            // what the last refit made the window, as Begin returned it
ImVec2 g_fitDisplay(0.0f, 0.0f);
float  g_fitScale = 0.0f;                // 0 = never fitted: the first use
bool   g_userSized = false;              // the player resized it since the last refit
bool   g_justFit = false;                // the refit was this frame: Begin's size is the one to remember

void PlaceWindow() {
    const ImVec2 display = ImGui::GetIO().DisplaySize;
    const float scale = ui::scale::Ui();
    const float margin = S(8.f);
    const ImVec2 lo(margin, std::max(margin, display.y * kHotbarShare));
    const ImVec2 hi(display.x - margin, display.y - margin);
    const ImVec2 room(std::max(hi.x - lo.x, 1.0f), std::max(hi.y - lo.y, 1.0f));
    // The minimum yields to a display smaller than it, so the window never exceeds what is on screen.
    const ImVec2 minSize(std::min(S(720.f), room.x), std::min(S(320.f), room.y));
    ImGui::SetNextWindowSizeConstraints(minSize, room);
    if (g_fitScale == scale && g_fitDisplay.x == display.x && g_fitDisplay.y == display.y) return;
    ImVec2 size(std::max(S(820.f), display.x * kDisplayShare), std::max(S(460.f), display.y * kDisplayShare));
    if (g_userSized && g_fitScale > 0.0f)
        size = ImVec2(g_winSize.x * scale / g_fitScale, g_winSize.y * scale / g_fitScale);
    size.x = std::clamp(size.x, minSize.x, room.x);
    size.y = std::clamp(size.y, minSize.y, room.y);
    const ImVec2 pos(std::clamp(g_winPos.x, lo.x, hi.x - size.x), std::clamp(g_winPos.y, lo.y, hi.y - size.y));
    ImGui::SetNextWindowSize(size, ImGuiCond_Always);
    ImGui::SetNextWindowPos(pos, ImGuiCond_Always);
    g_fitScale = scale;
    g_fitDisplay = display;
    g_userSized = false;
    g_justFit = true;
}

// After Begin: what the window is now, for the next refit to start from, and whether the player resized it.
void NoteWindow() {
    g_winPos = ImGui::GetWindowPos();
    g_winSize = ImGui::GetWindowSize();
    if (g_justFit) {
        g_setSize = g_winSize;
        g_justFit = false;
    } else if (std::fabs(g_winSize.x - g_setSize.x) > 1.5f || std::fabs(g_winSize.y - g_setSize.y) > 1.5f) {
        g_userSized = true;
    }
}

}  // namespace

void Init() {
    // Dev items show only when the dev switch is on AND the master isn't killed --
    // [dev] enabled=0 forces every dev feature off (this replaces the per-module
    // MasterEnabled() checks the migrated dev modules used to do in their Init).
    g_devMode = ::coop::config::MasterEnabled() &&
                ::coop::config::ResolveFlag(::coop::config_registry::rows::devkeys);
}

bool DevMode() {
    // The dev switch (this machine's own) AND something to show: host authority, or a local grant
    // from the host. Render-thread safe.
    return g_devMode &&
           (::coop::dev_gate::Allowed() || ::coop::session::local_grants::AnyDevLocal());
}

bool DrawnSelection(const char* category, const char* sub) {
    const uint32_t v = g_drawn.load(std::memory_order_acquire);
    if (v == 0 || !category || !sub) return false;
    const auto& tree = Tree();
    const uint32_t c = (v >> 16) - 1, s = (v & 0xFFFF) - 1;
    return c < tree.size() && s < tree[c].subs.size() && std::strcmp(tree[c].name, category) == 0 &&
           std::strcmp(tree[c].subs[s].name, sub) == 0;
}

void RequestSelect(const char* category, const char* sub) {
    if (!category || !sub || g_wantSelect.load(std::memory_order_acquire)) return;
    g_wantCat = category;
    g_wantSub = sub;
    g_drawn.store(0, std::memory_order_release);   // DrawnSelection waits for a draw after this
    g_wantSelect.store(true, std::memory_order_release);
}

void Render() {
    const bool devMode = DevMode();
    const auto& tree = Tree();

    if (g_wantSelect.exchange(false, std::memory_order_acq_rel)) {
        for (const auto& cat : tree) {
            if (g_wantCat != cat.name) continue;
            for (const auto& sub : cat.subs) {
                if (g_wantSub != sub.name) continue;
                g_selCat = &cat;
                g_selSub = &sub;
            }
        }
    }

    // A pane is drawn only under the dev switch: a selection does not outlive it.
    if (!devMode) {
        g_selCat = nullptr;
        g_selSub = nullptr;
    }

    PlaceWindow();
    const bool windowOpen = ImGui::Begin("VOTV Coop  -  Developer menu", nullptr, ImGuiWindowFlags_NoCollapse);
    NoteWindow();
    if (!windowOpen) {
        ImGui::End();
        return;
    }

    // Left: nav tree. A category renders as a FRAMED section bar (solid frame + taller row) so it clearly
    // outranks its plain, indented sub-category items below. NoTreePushOnOpen -> we own the child indent
    // explicitly (no TreePop bookkeeping).
    ImGui::BeginChild("##nav", ImVec2(S(185.f), 0), ImGuiChildFlags_Borders);
    if (devMode) DrawNavTree(tree);
    ImGui::EndChild();

    ImGui::SameLine();

    // Right: the selected subcategory's controls.
    // The pane's text wraps to the pane instead of running past its edge, and a row of controls wider than the pane
    // scrolls sideways: a line of this pane is never cut off with no way to read it.
    ImGui::BeginChild("##content", ImVec2(0, 0), ImGuiChildFlags_Borders, ImGuiWindowFlags_HorizontalScrollbar);
    if (g_selCat && g_selSub) {
        ImGui::TextDisabled("%s  >  %s", Name(g_selCat->name), Name(g_selSub->name));
        ImGui::Separator();
        ImGui::PushTextWrapPos(0.0f);
        DevToolLine();
        for (const auto pane : g_selSub->panes) pane();
        ImGui::PopTextWrapPos();
        const uint32_t cat = static_cast<uint32_t>(g_selCat - tree.data());
        const uint32_t sub = static_cast<uint32_t>(g_selSub - g_selCat->subs.data());
        g_drawn.store(((cat + 1) << 16) | (sub + 1), std::memory_order_release);
    } else {
        // Which graphics API this session is running on (the overlay knows because it renders through it).
        // Answers "why does X look/behave different for me" without digging through logs. The menu draws
        // only once the overlay is up, after a seam selected the RHI.
        const char* rhi = ui::overlay_backend::Kind();
        char line[256];
        l10n::Fmt(line, sizeof(line), l10n::T("Graphics API: %s"), rhi ? rhi : "?");
        ImGui::TextDisabled("%s", line);
    }
    ImGui::EndChild();

    ImGui::End();
}

}  // namespace ui::dev_menu
