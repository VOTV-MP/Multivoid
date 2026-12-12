// ui/cheat_events_pane.cpp -- F1 > Host tools > Events (and, when the host allows it, Player tools > Events).
//
// The game's events, grouped by kind, each a button that triggers it: the table coop/dev/event_trigger keeps from the
// game's own event list. A trigger is coop::cheats::FireEvent -- run at once by the host (its watch broadcasts the fire
// and every client replays it), asked of the host by a client. A player is offered only the events that do not move
// players or advance the story. On the host, an event that arms a level volume also gets a Complete now button that
// completes it, and a dangerous event asks for Ctrl+click. Each risky event also says so in a word beside its time.
//
// Each event also has a Bind button that puts it on a key; the binds themselves (store, judge, fire) are in
// ui/cheat_event_binds, and this pane draws what that half reports.

#include "ui/cheat_panes.h"

#include "coop/cheats/cheat_request.h"
#include "coop/cheats/cheat_run.h"
#include "coop/dev/dev_gate.h"
#include "coop/dev/event_force.h"
#include "coop/dev/event_trigger.h"
#include "l10n/l10n.h"
#include "ui/cheat_event_binds.h"
#include "ui/f1_search.h"
#include "ui/help_marker.h"
#include "ui/overlay_hotkeys.h"
#include "ui/palette.h"
#include "ui/scale.h"
#include "ui/status_label.h"

#include "imgui.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <string>

namespace ui::cheat_panes {
namespace {

using ui::scale::S;
namespace ET = coop::dev::event_trigger;
namespace EF = coop::dev::event_force;
namespace CH = coop::cheats;
namespace GK = coop::input::game_key_use;
using Refusal = BindRefusal;

const ui::f1_search::Entry kSearch[] = {
    {"Host tools", "Events", "event_search", L10N_MARK("Search events..."),
     L10N_MARK("Trigger a game event. 'day N' is the day it unlocks; the blue time is when the game schedules it."),
     "trigger spooky happening scheduled event early fire start story creature dream scare day unlock rain fog storm"},
    {"Host tools", "Events", "event_bind", L10N_MARK("Bind"),
     L10N_MARK("Bind puts an event on a key of your keyboard."), "key keybind hotkey shortcut assign press button"},
};
const ui::f1_search::Entry kSearchHost[] = {
    {"Host tools", "Events", "force_now", L10N_MARK("Complete now"),
     L10N_MARK("An event with a level volume only arms it: walk in, or press Complete now. Events marked Dangerous can "
               "wreck a save: Ctrl+click."),
     "force finish level volume armed fire walk in dangerous wreck save"},
};
const ui::f1_search::Registrar kSearchReg(kSearch);
const ui::f1_search::Registrar kSearchRegPlayers(kSearch, "Player tools");
const ui::f1_search::Registrar kSearchRegHost(kSearchHost);

bool ContainsI(const char* hay, const char* needle) {
    if (!needle[0]) return true;
    for (const char* h = hay; *h; ++h) {
        const char* a = h;
        const char* b = needle;
        while (*a && *b && std::tolower(static_cast<unsigned char>(*a)) == std::tolower(static_cast<unsigned char>(*b))) {
            ++a;
            ++b;
        }
        if (!*b) return true;
    }
    return false;
}

// The native trigger time as the pane shows it: an HH:MM anchor as it is, the table's words translated.
const char* TimeText(const char* t) {
    if (std::strcmp(t, "trigger") == 0) return l10n::T("trigger");
    if (std::strcmp(t, "rep-gated") == 0) return l10n::T("rep-gated");
    if (std::strcmp(t, "ambient") == 0) return l10n::T("ambient");
    return t;
}

// The refusal as one line in the player's language (the render thread's: it holds no engine pointer).
std::string RefusalText(const Refusal& r) {
    char body[320];
    if (r.ours == ui::overlay_hotkeys::Function::CloseWindow) {
        std::snprintf(body, sizeof(body), "%s", l10n::T("Alt+F4 closes the game window, so it cannot be an event key."));
    } else if (r.ours != ui::overlay_hotkeys::Function::None) {
        const char* what = "";
        switch (r.ours) {
            case ui::overlay_hotkeys::Function::Menu: what = l10n::T("opening this menu"); break;
            case ui::overlay_hotkeys::Function::PlayerList: what = l10n::T("the player list"); break;
            case ui::overlay_hotkeys::Function::Chat: what = l10n::T("chat"); break;
            case ui::overlay_hotkeys::Function::VoicePanel: what = l10n::T("the voice panel"); break;
            case ui::overlay_hotkeys::Function::PushToTalk: what = l10n::T("push-to-talk"); break;
            case ui::overlay_hotkeys::Function::Radio: what = l10n::T("the radio"); break;
            case ui::overlay_hotkeys::Function::Whisper: what = l10n::T("whispering"); break;
            case ui::overlay_hotkeys::Function::MicMute: what = l10n::T("muting the microphone"); break;
            default: break;
        }
        l10n::Fmt(body, sizeof(body), l10n::T("%1$s is Multivoid's own key for %2$s."), r.baseKeyText.c_str(), what);
    } else if (r.needsCtrl) {
        std::snprintf(body, sizeof(body), "%s",
                      l10n::T("This event can wreck a save, so only a Ctrl combination can be bound to it."));
    } else {
        switch (r.kind) {
            case GK::Kind::KeyUsed:
                l10n::Fmt(body, sizeof(body), l10n::T("%1$s is the game's key for \"%2$s\"."), r.keyText.c_str(),
                          r.why.actions.c_str());
                break;
            case GK::Kind::ModifierUsed:
                l10n::Fmt(body, sizeof(body),
                          l10n::T("%1$s would take the game's key %2$s (\"%3$s\") whenever you hold %4$s (\"%5$s\")."),
                          r.keyText.c_str(), r.baseKeyText.c_str(), r.why.actions.c_str(), r.why.modifier.c_str(),
                          r.why.modActions.c_str());
                break;
            case GK::Kind::Unreadable:
                std::snprintf(body, sizeof(body), "%s", l10n::T("The game's own key list could not be read."));
                break;
            default:
                return {};
        }
    }
    char line[640];
    if (r.wasSaved)
        l10n::Fmt(line, sizeof(line), l10n::T("Saved keybind for %1$s removed: %2$s"), r.eventName.c_str(), body);
    else
        l10n::Fmt(line, sizeof(line), l10n::T("Not bound to %1$s: %2$s Pick another key."), r.eventName.c_str(), body);
    return line;
}

}  // namespace

void RenderEvents() {
    const BindView binds = ReadBindView();
    const bool authority = coop::dev_gate::Allowed();
    const bool canAsk = CH::CanAsk();   // a client's menu offers nothing the host would drop
    if (authority) EF::RequestRefresh();   // keeps the ARMED badges live while the pane is open
    ImGui::TextDisabled("%s", l10n::T("Trigger a game event. 'day N' is the day it unlocks; the blue time is when the game "
                                      "schedules it."));
    if (authority) {
        ImGui::TextDisabled("%s", l10n::T("An event with a level volume only arms it: walk in, or press Complete now. "
                                          "Events marked Dangerous can wreck a save: Ctrl+click."));
        ui::f1_search::Anchor("force_now");
    }
    ImGui::TextDisabled("%s", l10n::T("Bind puts an event on a key of your keyboard."));
    ui::f1_search::Anchor("event_bind");
    ImGui::SameLine();
    ui::help_marker::HelpMarker(L10N_MARK(
        "Click Bind, then press the key (or Ctrl, Shift or Alt with a key). A key the game already uses, such as E, "
        "or one of Multivoid's own keys, such as T for chat, is refused, so a bound key never takes one of your "
        "controls away; Ctrl, Shift or Alt with a key is allowed only when the game does not use that combination, and "
        "an event that can wreck a save takes only a Ctrl combination. "
        "Right-click a bound key to clear it."));
    static char filter[32] = {};
    ImGui::SetNextItemWidth(S(180.f));
    ImGui::InputTextWithHint("##evfilter", l10n::T("Search events..."), filter, sizeof(filter));
    ui::f1_search::Anchor("event_search");
    const std::string status = CH::StatusLine(CH::LastStatus());
    if (!status.empty()) {
        ImGui::SameLine();
        ImGui::TextDisabled("%s", status.c_str());
    }
    if (binds.checking) ImGui::TextDisabled("%s", l10n::T("Checking your saved keybinds against the game's keys..."));
    if (binds.unavailable) {
        ImGui::PushStyleColor(ImGuiCol_Text, ui::palette::kErrorTextSoft);
        ImGui::TextWrapped("%s", l10n::T("Your saved keybinds are off: the game's own key list could not be read."));
        ImGui::PopStyleColor();
    }
    if (binds.refusal.Active()) {
        ImGui::PushStyleColor(ImGuiCol_Text, ui::palette::kErrorTextSoft);
        ImGui::TextWrapped("%s", RefusalText(binds.refusal).c_str());
        ImGui::PopStyleColor();
    }
    ImGui::Separator();
    // No sideways scroll: the description column stretches to what the fixed columns leave, and its text wraps.
    ImGui::BeginChild("##evlist", ImVec2(0, 0), ImGuiChildFlags_None);

    // The risk column: a word per risky event, the colour its second carrier. Every fixed column is as wide as its
    // widest content, so the columns line up across rows and across the category tables.
    const char* const dangerWord = l10n::T("Dangerous");
    const char* const cautionWord = l10n::T("Careful");
    const ImGuiStyle& st = ImGui::GetStyle();
    const float pad = st.CellPadding.x * 2.0f;
    const float riskW = std::max(ImGui::CalcTextSize(dangerWord).x, ImGui::CalcTextSize(cautionWord).x) + pad;
    const float nameW = S(150.f) + pad;
    const float bindW = S(78.f) + S(2.0f) + S(18.0f) + pad;
    char dayProbe[32];
    l10n::Fmt(dayProbe, sizeof(dayProbe), l10n::T("day %d"), 88);
    const float dayW = ImGui::CalcTextSize(dayProbe).x + pad;
    const char* const timeProbes[] = {TimeText("trigger"), TimeText("rep-gated"), TimeText("ambient"), "00:00"};
    float timeW = 0.0f;
    for (const char* t : timeProbes) timeW = std::max(timeW, ImGui::CalcTextSize(t).x);
    timeW += pad;
    ET::Category lastCat = ET::Category::COUNT;
    bool haveCat = false;
    bool inTable = false;
    for (const auto& ev : ET::Events()) {
        const bool danger = ev.risk == ET::Risk::Dangerous;
        if (!authority && !CH::OpenToPlayers(ev)) continue;
        const char* catName = l10n::T(ET::CategoryName(ev.cat));
        const char* mech = l10n::T(ev.mechanism);
        if (filter[0] && !ContainsI(ev.name, filter) && !ContainsI(catName, filter) && !ContainsI(ev.time, filter) &&
            !ContainsI(mech, filter))
            continue;
        if (!haveCat || ev.cat != lastCat) {
            if (inTable) {
                ImGui::EndTable();
                ImGui::PopID();
            }
            lastCat = ev.cat;
            haveCat = true;
            ImGui::SeparatorText(catName);
            // One table per category, set up alike, so a heading can stand between them and the columns still align.
            ImGui::PushID(static_cast<int>(ev.cat));
            inTable = ImGui::BeginTable("##events", 6, ImGuiTableFlags_RowBg | ImGuiTableFlags_PadOuterX);
            if (!inTable) ImGui::PopID();
            else {
                ImGui::TableSetupColumn("##event", ImGuiTableColumnFlags_WidthFixed, nameW);
                ImGui::TableSetupColumn("##bind", ImGuiTableColumnFlags_WidthFixed, bindW);
                ImGui::TableSetupColumn("##day", ImGuiTableColumnFlags_WidthFixed, dayW);
                ImGui::TableSetupColumn("##time", ImGuiTableColumnFlags_WidthFixed, timeW);
                ImGui::TableSetupColumn("##risk", ImGuiTableColumnFlags_WidthFixed, riskW);
                ImGui::TableSetupColumn("##what", ImGuiTableColumnFlags_WidthStretch);
            }
        }
        if (!inTable) continue;
        ImGui::TableNextRow();
        ImGui::TableSetColumnIndex(0);
        if (danger)
            ImGui::PushStyleColor(ImGuiCol_Text, ui::palette::kErrorText);
        else if (ev.risk == ET::Risk::Caution)
            ImGui::PushStyleColor(ImGuiCol_Text, ui::palette::kCautionText);
        ImGui::BeginDisabled(!canAsk);
        const bool clicked = ImGui::Button(ev.name, ImVec2(S(150.f), 0));
        ImGui::EndDisabled();
        if (ev.risk != ET::Risk::Safe) ImGui::PopStyleColor();
        const bool hoveredBtn = ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled);

        ImGui::TableSetColumnIndex(1);
        ImGui::PushID(ev.name);
        const bool isCap = (binds.capturing == ev.name);
        const auto bindIt = binds.keyText.find(ev.name);
        const bool hasBind = bindIt != binds.keyText.end();
        const std::string keyText = hasBind ? bindIt->second : std::string();

        char bindLabel[64];
        if (isCap) {
            std::snprintf(bindLabel, sizeof(bindLabel), "%s##bind", l10n::T("Press key..."));
            ImGui::PushStyleColor(ImGuiCol_Button, ui::palette::kButtonCapture);
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ui::palette::kButtonCaptureHover);
        } else if (hasBind) {
            std::snprintf(bindLabel, sizeof(bindLabel), "%s##bind", keyText.c_str());
            ImGui::PushStyleColor(ImGuiCol_Button, ui::palette::kButtonBound);
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ui::palette::kButtonBoundHover);
        } else {
            std::snprintf(bindLabel, sizeof(bindLabel), "%s##bind", l10n::T("Bind"));
        }

        if (ImGui::Button(bindLabel, ImVec2(S(78.f), 0))) {
            if (isCap) CancelEventBindCapture();
            else BeginEventBindCapture(ev.name);
        }
        if (isCap || hasBind) ImGui::PopStyleColor(2);
        if (hasBind && ImGui::IsItemClicked(ImGuiMouseButton_Right)) ClearEventBind(ev.name);
        if (ImGui::IsItemHovered()) {
            if (isCap) {
                ImGui::SetTooltip("%s", l10n::T("Press any key (or Ctrl/Shift/Alt + key). Esc to cancel."));
            } else if (hasBind && (binds.checking || binds.unavailable)) {
                ImGui::SetTooltip("%s", l10n::T("Not active: this key has not been checked against the game's keys."));
            } else if (hasBind) {
                char btip[128];
                l10n::Fmt(btip, sizeof(btip), l10n::T("Bound to %s. Click to rebind, right-click to clear."),
                          keyText.c_str());
                ImGui::SetTooltip("%s", btip);
            } else {
                ImGui::SetTooltip("%s", l10n::T("Click to assign a keybind to this event."));
            }
        }
        ImGui::SameLine(0.0f, S(2.0f));
        const float clearW = S(18.0f);
        if (hasBind) {
            if (ImGui::Button(l10n::Label(l10n::Tc("f1", "x"), "clear"), ImVec2(clearW, 0))) ClearEventBind(ev.name);
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", l10n::T("Clear keybind"));
        } else {
            ImGui::Dummy(ImVec2(clearW, 0));
        }
        ImGui::PopID();

        ImGui::TableSetColumnIndex(2);
        ImGui::AlignTextToFramePadding();
        char dayText[32];
        if (ev.dayZ >= 0) l10n::Fmt(dayText, sizeof(dayText), l10n::T("day %d"), ev.dayZ);
        else std::snprintf(dayText, sizeof(dayText), "-");
        ImGui::TextDisabled("%s", dayText);
        ImGui::TableSetColumnIndex(3);
        ImGui::AlignTextToFramePadding();
        ImGui::PushStyleColor(ImGuiCol_Text, ui::palette::kTimeText);
        ImGui::TextUnformatted(TimeText(ev.time));
        ImGui::PopStyleColor();
        ImGui::TableSetColumnIndex(4);
        if (ev.risk != ET::Risk::Safe) {
            ImGui::AlignTextToFramePadding();
            ui::status_label::StatusLabel(danger ? ui::status_label::Status::Danger : ui::status_label::Status::Warn,
                                          danger ? dangerWord : cautionWord);
        }
        // The description is the stretch column: the volume's state and its Complete now button, then what the event
        // does, wrapped to the column.
        ImGui::TableSetColumnIndex(5);
        bool forceClicked = false;
        const EF::BoxStatus box = authority ? EF::StatusFor(ev.name) : EF::BoxStatus{};
        if (box.hasBox) {
            namespace SL = ui::status_label;
            // Each piece shares the line only when it fits what the column has left; a piece that would stand past the
            // column's edge drops to the next line, so the wrapped description below never starts beyond it (a text
            // wrap that starts past its edge breaks at every letter and makes one row as tall as the whole list).
            const float colRight = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
            const float gap = st.ItemSpacing.x;
            ImGui::AlignTextToFramePadding();
            if (!box.resolved) SL::StatusLabel(SL::Status::Quiet, l10n::T("Volume unknown"));
            else if (box.shots == 0) SL::StatusLabel(SL::Status::Ok, l10n::T("Fired"));
            else if (box.armed) SL::StatusLabel(SL::Status::Warn, l10n::T("Armed: walk in"));
            else SL::StatusLabel(SL::Status::Quiet, l10n::T("Waits for a volume"));
            const char* const forceWord = l10n::T("Complete now");
            const float forceW = ImGui::CalcTextSize(forceWord).x + st.FramePadding.x * 2.0f;
            if (colRight - ImGui::GetItemRectMax().x - gap >= forceW) ImGui::SameLine();
            ImGui::PushID(ev.name);
            forceClicked = ImGui::SmallButton(l10n::Label(forceWord, "force_now"));
            ImGui::PopID();
            if (colRight - ImGui::GetItemRectMax().x - gap >= S(120.f)) ImGui::SameLine();
        }
        ImGui::AlignTextToFramePadding();
        ImGui::PushTextWrapPos(0.0f);
        ImGui::TextDisabled("%s", mech);
        ImGui::PopTextWrapPos();
        if (hoveredBtn) {
            char tip[512];
            if (danger)
                // deslop: allow hard-wrap -- a two-line structured tooltip: what the event is, then its warning
                l10n::Fmt(tip, sizeof(tip), l10n::T("%1$s  |  %2$s\nCan wreck a save: Ctrl+click to trigger."), catName, mech);
            else
                l10n::Fmt(tip, sizeof(tip), l10n::T("%1$s  |  %2$s"), catName, mech);
            // The button is off when a client cannot ask yet; the tooltip says so, since a grey button gives no reason.
            ImGui::BeginTooltip();
            ImGui::TextUnformatted(tip);
            if (!canAsk) ImGui::TextDisabled("%s", l10n::T("Not available right now: the host is not ready for another request."));
            ImGui::EndTooltip();
        }
        if (clicked && (!danger || ImGui::GetIO().KeyCtrl)) CH::FireEvent(ev.name);
        if (forceClicked && (!danger || ImGui::GetIO().KeyCtrl)) EF::ForceNow(ev.name);
    }
    if (inTable) {
        ImGui::EndTable();
        ImGui::PopID();
    }
    ImGui::EndChild();
}

}  // namespace ui::cheat_panes
