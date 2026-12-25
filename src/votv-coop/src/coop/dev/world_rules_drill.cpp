// coop/dev/world_rules_drill.cpp -- see coop/dev/world_rules_drill.h.

#include "coop/dev/world_rules_drill.h"

#include "coop/comms/chat_table.h"
#include "coop/comms/chat_words.h"
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/config/setting_words.h"
#include "coop/dev/drill_chat.h"
#include "coop/dev/game_window.h"
#include "coop/dev/posted_click.h"
#include "coop/player/players_registry.h"
#include "coop/session/rig_verdict.h"
#include "coop/text/utf8_codec.h"
#include "harness/screenshot.h"
#include "l10n/l10n.h"
#include "mod_settings_drill_detail.h"   // pause::SendEscape
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_state.h"
#include "ue_wrap/world/game_mode.h"
#include "ue_wrap/world/game_rules.h"
#include "ue_wrap/world/game_rules_list.h"
#include "ui/mod_settings/mod_settings_calls.h"
#include "ui/native_pointer.h"
#include "ui/native_screen.h"
#include "ui/pause_menu_state.h"
#include "ui/pause_players/pause_players_dev.h"
#include "ui/world_rules_window.h"

#include <windows.h>

#include <atomic>
#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cwchar>
#include <string>
#include <vector>

namespace coop::dev::world_rules_drill {
namespace {

namespace CF = coop::config;
namespace CR = ::coop::config_registry;
namespace DC = coop::dev::drill_chat;
namespace GR = ue_wrap::game_rules;
namespace GW = coop::dev::game_window;
namespace NS = ui::native_screen;
namespace PC = coop::dev::posted_click;
namespace PD = ui::pause_players::dev;
namespace PS = coop::dev::mod_settings_drill::detail::pause;
namespace RL = ue_wrap::game_rules_list;
namespace RV = coop::rig_verdict;
namespace U  = ue_wrap::umg;
namespace WR = ui::world_rules_window;

constexpr const char* kTag = "world-rules";
// The lines the two peers sequence themselves on.
constexpr const char* kHostReady = "[WRD] host ready";
constexpr const char* kGuestOpen = "[WRD] guest open";
constexpr const char* kValues = "[WRD] values ";      // the host's changed flag, '|', a hash of its window's values
constexpr const char* kGuestHeld = "[WRD] guest held";
constexpr const char* kFailed = "[WRD] failed";
// Time bounds, each INVALID: a step of this peer's own screen, and one that waits on the other player.
constexpr uint64_t kStepBoundMs = 60000;
constexpr uint64_t kPeerBoundMs = 300000;
// Game ticks an effect may take to reach the screen once its cause has happened: after them it never will.
constexpr int kFollowTicks = 30;
// Game ticks for a posted key: the message is taken and the screen it reaches has answered, or it never will.
constexpr int kKeyTicks = 120;
constexpr size_t kRuleRows = 36;
// The strip's padding round its text, as the window builds it.
constexpr float kStripPadPx = NS::kNativeRingPx + 6.f;

// The window's sentences as written (its own msgids, looked up here so the screen is read against the catalogue).
constexpr const char* kNoteHost = "You can change these in Settings at any time.";
constexpr const char* kNoteGuest = "The host can change these in Settings at any time.";
constexpr const char* kModeHost = "Mode: %s. You change these in Start game, before the world is loaded.";
constexpr const char* kModeGuest = "Mode: %s. The host changes these in Start game, before the world is loaded.";
constexpr const char* kAllDefaults = "All of them are the game's defaults.";
constexpr const char* kPair = "%1$s: %2$s";
constexpr const char* kChatCtx = "settings row";
constexpr const char* kChatName = "Chat";
constexpr const char* kChatOwn = "Set by the host";

enum class Step {
    Ready, Escape, Menu, PressPlayers, Page, PressRules, Open, HoverLine, HoverChat, HoverRule,
    HostWaitGuest, HostChange, HostFollow, HostWaitHeld, HostBack, HostClosed,
    GuestSay, GuestValues, GuestFollow, GuestEscape, GuestClosed, GuestMenuClosed,
    Done
};
enum Role { kNone, kHost, kClient };

std::atomic<int>  g_role{kNone};
std::atomic<bool> g_peerReady{false};
Step              g_step = Step::Ready;
uint64_t          g_stepMs = 0;
int               g_ticks = 0;          // ticks an effect has been waited for in this step
PC::Aim           g_aim;
int               g_phase = 0;          // a press's or a hover's own phases
bool              g_changed = false;    // the host flipped the setting and has to give it back
bool              g_before = false;     // ...which read this before
std::vector<uint8_t> g_running;         // the running rules as they were before the window opened
std::string       g_hostValues;         // the guest: the hash of what the host said its window reads
bool              g_hostFlag = false;   // the guest: the value the host said the setting holds

bool Armed() {
    static const bool s = CF::ResolveEnum(CR::rows::world_rules_drill) != "off";
    return s;
}

std::string Red() {
    static const std::string s = CF::ResolveEnum(CR::rows::world_rules_drill_red);
    return s;
}

bool IsHost() { return g_role.load(std::memory_order_acquire) == kHost; }
const char* RoleName() { return IsHost() ? "host" : "client"; }

void Go(Step s) {
    g_step = s;
    g_stepMs = ::GetTickCount64();
    g_ticks = 0;
    g_phase = 0;
    PC::Forget(g_aim);
}

// The setting goes back to what it was: the drill leaves the install as it found it.
void GiveSettingBack() {
    if (!g_changed) return;
    g_changed = false;
    CF::SetForSession(CR::rows::world_ragdoll_plush, g_before ? "1" : "0");
}

void Finish(RV::Outcome o, const char* fmt, ...) {
    if (g_step == Step::Done) return;
    char what[360];
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(what, sizeof(what), fmt, args);
    va_end(args);
    GiveSettingBack();
    ui::native_pointer::Release();
    RV::Say(kTag, o, "%s: %s", RoleName(), what);
    if (!IsHost() && o != RV::Outcome::Pass) DC::Say(kFailed);
    Go(Step::Done);
}

std::string Narrow(const std::wstring& w) { return coop::text::ToUtf8(w); }
std::wstring Wide(const char* utf8) { return coop::text::FromUtf8Lossy(utf8); }

std::wstring TextOf(void* textBlock) {
    std::wstring out;
    if (textBlock) ui::mod_settings::calls::GetText(textBlock, L"TextBlock", L"GetText", out);
    return out;
}

struct Rc {
    float l = 0.f, t = 0.f, r = 0.f, b = 0.f;
};

bool RectOf(void* widget, Rc& out) {
    ue_wrap::FVector2D at{}, size{};
    if (!widget || !U::WidgetScreenRect(widget, at, size) || size.X < 1.f || size.Y < 1.f) return false;
    out = Rc{at.X, at.Y, at.X + size.X, at.Y + size.Y};
    return true;
}

// The game window's client area in the space WidgetScreenRect reports in: desktop pixels.
bool ClientRect(Rc& out) {
    const HWND win = GW::GameWindow();
    POINT origin{0, 0};
    RECT client{};
    if (!win || !::ClientToScreen(win, &origin) || !::GetClientRect(win, &client)) return false;
    out = Rc{static_cast<float>(origin.x), static_cast<float>(origin.y), static_cast<float>(origin.x + client.right),
             static_cast<float>(origin.y + client.bottom)};
    return true;
}

bool Inside(const Rc& a, const Rc& box) {
    return a.l >= box.l - 1.f && a.t >= box.t - 1.f && a.r <= box.r + 1.f && a.b <= box.b + 1.f;
}

void Shot() {
    const std::wstring file = std::wstring(L"world-rules-") + (IsHost() ? L"host.png" : L"client.png");
    const bool ok = harness::screenshot::CaptureNamed(file.c_str());
    UE_LOGI("world_rules_drill: shot coop-screenshots/%ls %s", file.c_str(), ok ? "written" : "NOT written");
}

// ---- a posted press ------------------------------------------------------------------------------------------------

// True once the click the press made has been handled to its end; an unrecoverable press ends the run.
bool Press(void* widget, const char* what) {
    if (!widget) return false;
    switch (g_phase) {
    case 0:
        switch (PC::AimAtWidget(g_aim, widget)) {
        case PC::Aimed::Wait: break;
        case PC::Aimed::NoWindow: Finish(RV::Outcome::Invalid, "the game window was not found to post to"); break;
        case PC::Aimed::Covered: Finish(RV::Outcome::Invalid, "%s: %s", what, PC::kCoveredText); break;
        case PC::Aimed::On: g_phase = 1; break;
        }
        return false;
    case 1:
        switch (PC::PostDown(g_aim, widget)) {
        case PC::Pressed::Sent: g_phase = 2; break;
        case PC::Pressed::Moved: g_phase = 0; break;
        case PC::Pressed::NoWindow: Finish(RV::Outcome::Invalid, "the game window was not found to post to"); break;
        }
        return false;
    case 2:
        switch (PC::AwaitPress(g_aim, widget, what)) {
        case PC::Landing::Wait: break;
        case PC::Landing::Lost: g_phase = 0; break;
        case PC::Landing::GaveUp: Finish(RV::Outcome::Invalid, "%s: %s", what, PC::kNeverPressedText); break;
        case PC::Landing::Landed:
            if (!PC::PostUp(g_aim)) Finish(RV::Outcome::Invalid, "the game window was not found to post to");
            else g_phase = 3;
            break;
        }
        return false;
    default:
        if (!PC::ClickHandled(g_aim)) return false;
        if (const char* lost = PC::LostClick(false)) {
            Finish(RV::Outcome::Invalid, "%s: %s", what, lost);
            return false;
        }
        return true;
    }
}

// ---- the judges ----------------------------------------------------------------------------------------------------

// The host's shared rows a player finds in Settings: what the window's left side has to show, counted from the registry's own lines.
size_t SharedInSettings() {
    size_t count = 0, n = 0;
    const CR::Row* rows = CR::Rows(count);
    for (size_t i = 0; i < count; ++i)
        if (CR::IsReplicated(&rows[i]) && CR::IsInSettings(&rows[i])) ++n;
    return n;
}

std::wstring HeldWords(const CR::Row* row) {
    const std::string held = CF::ResolvedText(*row, CF::EffectiveText(*row));
    return Wide(CF::setting_words::Words(row, held).c_str());
}

// The co-op lines stand and the waiting line does not, or the other way round.
bool LinesShown(const WR::Parts& p, bool shown) {
    const auto waiting = U::WidgetVisibility(p.waiting), lines = U::WidgetVisibility(p.coopBox);
    return waiting && lines && (*waiting == 1) == shown && (*lines == 1) != shown;
}

bool JudgeLines(const WR::Parts& p) {
    const std::wstring note = TextOf(p.note);
    const std::wstring wanted = Wide(l10n::T(IsHost() ? kNoteHost : kNoteGuest));
    if (note != wanted) {
        Finish(RV::Outcome::Fail, "the line over the co-op rules reads '%s' where '%s' was due", Narrow(note).c_str(),
               Narrow(wanted).c_str());
        return false;
    }
    const wchar_t* const mode = ue_wrap::game_mode::Name(ue_wrap::game_mode::ReadLocal());
    if (!mode) {
        Finish(RV::Outcome::Invalid, "the running world's mode did not read");
        return false;
    }
    char line[256];
    const std::string name = Narrow(mode);
    l10n::Fmt(line, sizeof(line), l10n::T(IsHost() ? kModeHost : kModeGuest), name.c_str());
    if (TextOf(p.mode) != Wide(line)) {
        Finish(RV::Outcome::Fail, "the mode line reads '%s' where '%s' was due", Narrow(TextOf(p.mode)).c_str(), line);
        return false;
    }
    if (!LinesShown(p, true)) {
        Finish(RV::Outcome::Fail, "the window still says it waits for the host's settings");
        return false;
    }
    const std::vector<WR::CoopLine>& lines = WR::DevCoopLines();
    if (lines.empty() || lines.size() != SharedInSettings()) {
        Finish(RV::Outcome::Fail, "%zu co-op lines where the registry has %zu shared rows in Settings", lines.size(),
               SharedInSettings());
        return false;
    }
    for (const WR::CoopLine& c : lines) {
        if (TextOf(c.label) != Wide(l10n::T(CR::RowLabel(c.row)))) {
            Finish(RV::Outcome::Fail, "the line of %s is named '%s', not its own label", c.row->key,
                   Narrow(TextOf(c.label)).c_str());
            return false;
        }
        if (TextOf(c.value) != HeldWords(c.row)) {
            Finish(RV::Outcome::Fail, "the line of %s reads '%s' where the held value is '%s'", c.row->key,
                   Narrow(TextOf(c.value)).c_str(), Narrow(HeldWords(c.row)).c_str());
            return false;
        }
    }
    return true;
}

// Every row disabled and showing the running rule, and the changed line naming exactly what differs from the defaults.
bool JudgeRules(const WR::Parts& p) {
    std::vector<RL::Row> rows;
    if (!RL::ReadRows(p.list, rows) || rows.size() != kRuleRows) {
        Finish(RV::Outcome::Fail, "the game's list holds %zu rows where it has %zu", rows.size(), kRuleRows);
        return false;
    }
    for (const wchar_t* name : {L"button_save", L"button_reset", L"Image_0"}) {
        const auto shown = U::WidgetVisibility(NS::DonorField(p.list, name));
        if (!shown || *shown != 1) {
            Finish(RV::Outcome::Fail, "the list's %s is on the screen", Narrow(name).c_str());
            return false;
        }
    }
    ue_wrap::FVector2D whole{}, rowsBox{};
    if (!U::WidgetLocalSize(p.list, whole) || !U::WidgetLocalSize(NS::DonorField(p.list, L"scrollboxRoot"), rowsBox) ||
        rowsBox.Y < 1.f) {
        Finish(RV::Outcome::Invalid, "the list's size did not read");
        return false;
    }
    if (whole.Y - rowsBox.Y > 1.f) {
        Finish(RV::Outcome::Fail, "an empty strip %.0f high stands under the list's rows", whole.Y - rowsBox.Y);
        return false;
    }
    GR::Snapshot running;
    std::vector<GR::RuleField> defaults;
    if (!GR::ReadLocal(running) || !GR::ReadDefaultSavedRules(defaults)) {
        Finish(RV::Outcome::Invalid, "the running or the default rules did not read");
        return false;
    }
    const std::wstring changed = TextOf(p.changed);
    int differing = 0;
    for (const RL::Row& row : rows) {
        const std::string name = Narrow(row.name);
        if (!RL::ControlsDisabled(row.widget)) {
            Finish(RV::Outcome::Fail, "the row '%s' has a control a player could change", name.c_str());
            return false;
        }
        const GR::RuleField* const now = GR::NthOfKind(running.fields, row.kind, row.index);
        const GR::RuleField* const was = GR::NthOfKind(defaults, row.kind, row.index);
        if (!now || !was) {
            Finish(RV::Outcome::Invalid, "the row '%s' names no rule", name.c_str());
            return false;
        }
        if (row.hidden) continue;
        if (row.kind == GR::Kind::Bool && row.checked != now->bval) {
            Finish(RV::Outcome::Fail, "the row '%s' shows %d where the running rule %s is %d", name.c_str(),
                   row.checked ? 1 : 0, now->key.c_str(), now->bval ? 1 : 0);
            return false;
        }
        if (row.kind == GR::Kind::Float && std::fabs(std::wcstod(row.value.c_str(), nullptr) - now->fval) > 0.05) {
            Finish(RV::Outcome::Fail, "the row '%s' shows '%s' where the running rule %s is %g", name.c_str(),
                   Narrow(row.value).c_str(), now->key.c_str(), now->fval);
            return false;
        }
        if (row.kind == GR::Kind::Enum && ::_stricmp(Narrow(row.value).c_str(), now->valueName.c_str()) != 0) {
            Finish(RV::Outcome::Fail, "the row '%s' shows '%s' where the running rule %s is '%s'", name.c_str(),
                   Narrow(row.value).c_str(), now->key.c_str(), now->valueName.c_str());
            return false;
        }
        if (GR::SerializeRuleValue(*now) == GR::SerializeRuleValue(*was)) continue;
        ++differing;
        const std::string value = row.kind != GR::Kind::Bool ? Narrow(row.value)
                                  : std::string(l10n::Tc("setting_value", row.checked ? "On" : "Off"));
        char pair[192];
        l10n::Fmt(pair, sizeof(pair), l10n::T(kPair), name.c_str(), value.c_str());
        if (changed.find(Wide(pair)) == std::wstring::npos) {
            Finish(RV::Outcome::Fail, "the changed line reads '%s' and does not name '%s'", Narrow(changed).c_str(), pair);
            return false;
        }
    }
    if (!differing) {
        Finish(RV::Outcome::Invalid, "no rule differs from the game's defaults: start the host with "
                                     "new_game_rules=foodSpoilage=0");
        return false;
    }
    if (changed == Wide(l10n::T(kAllDefaults))) {
        Finish(RV::Outcome::Fail, "the changed line says nothing differs with %d rules off their defaults", differing);
        return false;
    }
    UE_LOGI("world_rules_drill: %s: %zu rows disabled, %d off their defaults, the line reads '%s'", RoleName(), rows.size(),
            differing, Narrow(changed).c_str());
    return true;
}

// The window stands whole inside the game's window.
bool JudgeFit(const WR::Parts& p) {
    Rc screen, note, strip, back;
    if (!ClientRect(screen) || !RectOf(p.note, note) || !RectOf(p.strip, strip) || !RectOf(p.back, back)) {
        Finish(RV::Outcome::Invalid, "the window's parts have no rect to judge");
        return false;
    }
    if (!Inside(note, screen) || !Inside(strip, screen) || !Inside(back, screen)) {
        Finish(RV::Outcome::Fail, "the window leaves the screen: top %.0f, Back's bottom %.0f, the screen %.0f to %.0f", note.t,
               back.b, screen.t, screen.b);
        return false;
    }
    return true;
}

bool RunningUntouched() {
    std::vector<uint8_t> now;
    if (!RL::ReadRunningBytes(now) || g_running.empty()) {
        Finish(RV::Outcome::Invalid, "the running rules did not read");
        return false;
    }
    if (now != g_running) {
        Finish(RV::Outcome::Fail, "the running rules changed while the window was open");
        return false;
    }
    return true;
}

// ---- the hovers ----------------------------------------------------------------------------------------------------

// The pointer goes onto `target`; once Slate reads it hovered the strip must come to read `due`, whole. True once it does.
bool Hover(const WR::Parts& p, void* target, const std::wstring& due, const char* what) {
    if (g_phase == 0) {
        switch (PC::AimAtWidget(g_aim, target)) {
        case PC::Aimed::Wait: break;
        case PC::Aimed::NoWindow: Finish(RV::Outcome::Invalid, "the game window was not found to post to"); break;
        case PC::Aimed::Covered: Finish(RV::Outcome::Invalid, "%s: %s", what, PC::kCoveredText); break;
        case PC::Aimed::On: g_phase = 1; break;
        }
        return false;
    }
    if (due.empty()) {
        Finish(RV::Outcome::Invalid, "%s has no description to show", what);
        return false;
    }
    // Some ticks after the text is in, its desired size is laid out.
    ++g_ticks;
    if (TextOf(p.description) != due) {
        if (g_ticks > kFollowTicks)
            Finish(RV::Outcome::Fail, "the pointer is on %s and the strip reads '%s'", what,
                   Narrow(TextOf(p.description)).substr(0, 80).c_str());
        return false;
    }
    if (g_ticks < 4) return false;
    ue_wrap::FVector2D text{}, box{};
    if (!U::WidgetDesiredSize(p.description, text) || !U::WidgetLocalSize(p.strip, box) || box.Y < 1.f) {
        Finish(RV::Outcome::Invalid, "the strip's size did not read");
        return false;
    }
    if (text.Y + 2.f * kStripPadPx > box.Y + 1.f) {
        Finish(RV::Outcome::Fail, "the description of %s is %.0f high in a strip of %.0f: it is cut", what, text.Y, box.Y);
        return false;
    }
    return true;
}

// The line of the longest description, so the strip's height is judged on it.
const WR::CoopLine* LongestLine() {
    const WR::CoopLine* best = nullptr;
    size_t length = 0;
    for (const WR::CoopLine& c : WR::DevCoopLines()) {
        const auto shown = U::WidgetVisibility(c.box);
        if (shown && *shown == 1) continue;   // a hidden line, as a cheat's with cheats off, has no place to point at
        const size_t n = Wide(l10n::T(c.row->desc)).size();
        if (n > length) {
            length = n;
            best = &c;
        }
    }
    return best;
}

// The chat's line: shown, named, reading the running table's preset (or that the host set his own), and the table's
// sentences in the strip while the pointer is on it. True once all of it holds.
bool JudgeChat(const WR::Parts& p) {
    const WR::CoopLine* const line = WR::DevChatLine();
    const auto shown = line ? U::WidgetVisibility(line->box) : std::nullopt;
    if (!shown || *shown == 1) {
        if (++g_ticks > kFollowTicks) Finish(RV::Outcome::Fail, "the window has no Chat line on the screen");
        return false;
    }
    const auto table = coop::chat_table::Current();
    const auto preset = coop::chat_channels::PresetOf(*table);
    const std::wstring name = Wide(l10n::Tc(kChatCtx, kChatName));
    const std::wstring value = Wide(preset == coop::chat_channels::Preset::Own
                                        ? l10n::T(kChatOwn)
                                        : coop::chat_words::PresetName(preset));
    if (TextOf(line->label) != name || TextOf(line->value) != value) {
        Finish(RV::Outcome::Fail, "the Chat line reads '%s: %s' where '%s: %s' was due", Narrow(TextOf(line->label)).c_str(),
               Narrow(TextOf(line->value)).c_str(), Narrow(name).c_str(), Narrow(value).c_str());
        return false;
    }
    std::string sentences;
    for (const std::string& sentence : coop::chat_words::Sentences(*table))
        sentences += (sentences.empty() ? "" : "\n") + sentence;
    return Hover(p, line->button, Wide(sentences.c_str()), "the Chat line");
}

// The first rule row the list's view holds, by its button.
void* RuleButtonInView(const WR::Parts& p, void*& row) {
    Rc list;
    if (!RectOf(p.list, list)) return nullptr;
    for (void* w : RL::Rows(p.list)) {
        void* const button = NS::DonorField(w, L"Button_147");
        Rc r;
        if (button && RectOf(button, r) && Inside(r, list)) {
            row = w;
            return button;
        }
    }
    return nullptr;
}

std::string ValuesLine() {
    std::string out;
    for (const WR::CoopLine& c : WR::DevCoopLines()) {
        if (!out.empty()) out += '|';
        out += Narrow(TextOf(c.value));
    }
    return out;
}

// The values as a short line the chat can carry whole: FNV-1a over them.
std::string ValuesHash() {
    uint64_t h = 1469598103934665603ull;
    for (const char c : ValuesLine()) h = (h ^ static_cast<uint8_t>(c)) * 1099511628211ull;
    char hex[24];
    std::snprintf(hex, sizeof(hex), "%016llx", static_cast<unsigned long long>(h));
    return hex;
}

const WR::CoopLine* RagdollLine() {
    for (const WR::CoopLine& c : WR::DevCoopLines())
        if (c.row == CR::rows::world_ragdoll_plush.row) return &c;
    return nullptr;
}

// ---- the steps -----------------------------------------------------------------------------------------------------

void Ready() {
    const bool up = IsHost() ? g_peerReady.load(std::memory_order_acquire) : DC::SeenHas(kHostReady);
    if (!up || !coop::players::Registry::Get().Local() || !PD::WatchesLive()) return;
    WR::DevSkipLoad(Red() == "load");
    WR::DevCompareWithItself(Red() == "defaults");
    if (IsHost()) DC::Say(kHostReady);
    Go(Step::Escape);
}

void OpenStep() {
    const WR::Parts* const p = WR::DevParts();
    if (!p) {
        if (++g_ticks > kFollowTicks) Finish(RV::Outcome::Fail, "the press on World rules opened no window");
        return;
    }
    Rc back, note;
    if (!RectOf(p->back, back) || !RectOf(p->note, note)) return;
    if (++g_ticks < 4) return;   // the layout of the first painted frames is still settling
    if (!JudgeFit(*p) || !JudgeLines(*p) || !JudgeRules(*p) || !RunningUntouched()) return;
    Go(Step::HoverLine);
}

void HoverSteps(const WR::Parts& p) {
    if (g_step == Step::HoverLine) {
        const WR::CoopLine* const line = LongestLine();
        if (!line) {
            Finish(RV::Outcome::Fail, "the window has no co-op line to point at");
            return;
        }
        if (Hover(p, line->button, Wide(l10n::T(line->row->desc)), line->row->key)) {
            Shot();
            Go(Step::HoverChat);
        }
        return;
    }
    if (g_step == Step::HoverChat) {
        if (JudgeChat(p)) Go(Step::HoverRule);
        return;
    }
    void* row = nullptr;
    void* const button = RuleButtonInView(p, row);
    if (!button) return;
    if (Hover(p, button, RL::Description(row), "a rule's row")) Go(IsHost() ? Step::HostWaitGuest : Step::GuestSay);
}

void HostSteps(const WR::Parts& p) {
    switch (g_step) {
    case Step::HostWaitGuest:
        if (DC::SeenHas(kGuestOpen)) Go(Step::HostChange);
        return;
    case Step::HostChange:
        g_before = CF::ResolveFlag(CR::rows::world_ragdoll_plush);
        g_changed = true;
        CF::SetForSession(CR::rows::world_ragdoll_plush, g_before ? "0" : "1");   // this session's, so no ini line is written
        Go(Step::HostFollow);
        return;
    case Step::HostFollow: {
        const WR::CoopLine* const line = RagdollLine();
        const bool follows = line && CF::ResolveFlag(CR::rows::world_ragdoll_plush) != g_before &&
                             TextOf(line->value) == HeldWords(line->row);
        if (!follows) {
            if (++g_ticks > kFollowTicks)
                Finish(RV::Outcome::Fail, "the host changed a setting and its open window did not follow");
            return;
        }
        UE_LOGI("world_rules_drill: host: the window reads %s", ValuesLine().c_str());
        DC::Say(std::string(kValues) + (g_before ? "0|" : "1|") + ValuesHash());
        Go(Step::HostWaitHeld);
        return;
    }
    case Step::HostWaitHeld:
        if (DC::SeenHas(kGuestHeld)) Go(Step::HostBack);
        return;
    case Step::HostBack:
        if (Press(p.back, "Back")) Go(Step::HostClosed);
        return;
    default:
        return;
    }
}

void HostClosed() {
    if (WR::DevParts()) {
        if (++g_ticks > kFollowTicks) Finish(RV::Outcome::Fail, "Back was pressed and the window is still open");
        return;
    }
    if (!RunningUntouched()) return;
    Finish(RV::Outcome::Pass, "both players read the rules, followed the change and closed the window");
}

void GuestSteps(const WR::Parts& p) {
    switch (g_step) {
    case Step::GuestSay:
        // As for a guest who opens the window before the host's settings are in: it waits, and the host's next row fills it.
        WR::DevHoldBack(true);
        if (!LinesShown(p, false)) {
            Finish(RV::Outcome::Fail, "with none of the host's settings in, the window does not say that it waits");
            return;
        }
        WR::DevHoldBack(false);
        DC::Say(kGuestOpen);
        Go(Step::GuestValues);
        return;
    case Step::GuestValues: {
        std::string rest;
        if (!DC::SeenRestOf(kValues, &rest) || rest.size() < 3) return;
        g_hostFlag = rest[0] == '1';
        g_hostValues = rest.substr(2);
        Go(Step::GuestFollow);
        return;
    }
    case Step::GuestFollow:
        // The host's row is the event; the window refills in the frames after it.
        if (CF::ResolveFlag(CR::rows::world_ragdoll_plush) != g_hostFlag) return;
        if (!LinesShown(p, true) || ValuesHash() != g_hostValues) {
            if (++g_ticks > kFollowTicks)
                Finish(RV::Outcome::Fail, "the host's row came and this window %s '%s', not the values the host's reads (its log)",
                       LinesShown(p, true) ? "reads" : "still waits over", ValuesLine().c_str());
            return;
        }
        Go(Step::GuestEscape);
        return;
    case Step::GuestEscape:
        if (!GW::PostKeyPress(VK_ESCAPE)) Finish(RV::Outcome::Invalid, "the game window was not found to post Escape to");
        else Go(Step::GuestClosed);
        return;
    default:
        return;
    }
}

void Run() {
    switch (g_step) {
    case Step::Ready:
        Ready();
        return;
    case Step::Escape:
        if (!PS::SendEscape()) Finish(RV::Outcome::Invalid, "the Escape event was not found on the local player");
        else Go(Step::Menu);
        return;
    case Step::Menu:
        if (ui::pause_menu_state::IsPauseMenuOpen() && PD::PlayersButton()) Go(Step::PressPlayers);
        return;
    case Step::PressPlayers:
        if (Press(PD::PlayersButton(), "the Players button")) Go(Step::Page);
        return;
    case Step::Page:
        if (!PD::PageShownNow() || !PD::WorldRulesButton()) return;
        if (!RL::ReadRunningBytes(g_running)) Finish(RV::Outcome::Invalid, "the running rules did not read");
        else Go(Step::PressRules);
        return;
    case Step::PressRules:
        if (Press(PD::WorldRulesButton(), "the World rules button")) Go(Step::Open);
        return;
    case Step::Open:
        OpenStep();
        return;
    case Step::HostClosed:
        HostClosed();
        return;
    case Step::GuestClosed:
        if (WR::DevParts()) {
            if (++g_ticks > kKeyTicks) Finish(RV::Outcome::Fail, "Escape was posted and the window is still open");
            return;
        }
        if (!GW::PostKeyPress(VK_ESCAPE)) Finish(RV::Outcome::Invalid, "the game window was not found to post Escape to");
        else Go(Step::GuestMenuClosed);
        return;
    case Step::GuestMenuClosed:
        if (ui::pause_menu_state::IsPauseMenuOpen()) {
            if (++g_ticks > kKeyTicks) Finish(RV::Outcome::Fail, "the next Escape did not reach the pause menu: it is still open");
            return;
        }
        if (!RunningUntouched()) return;
        UE_LOGI("[WORLD-RULES-DRILL] client: steps done, all held");
        DC::Say(kGuestHeld);
        ui::native_pointer::Release();
        Go(Step::Done);
        return;
    case Step::Done:
        return;
    default:
        break;
    }
    const WR::Parts* const p = WR::DevParts();
    if (!p) {
        if (g_step == Step::HostBack && g_phase == 3) {   // Back was pressed; the window is gone before the release is read back
            Go(Step::HostClosed);
            return;
        }
        Finish(RV::Outcome::Fail, "the window closed by itself");
        return;
    }
    if (g_step == Step::HoverLine || g_step == Step::HoverChat || g_step == Step::HoverRule) HoverSteps(*p);
    else if (IsHost()) HostSteps(*p);
    else GuestSteps(*p);
}

bool WaitsOnPeer(Step s) {
    return s == Step::Ready || s == Step::HostWaitGuest || s == Step::HostWaitHeld || s == Step::GuestValues ||
           s == Step::GuestFollow;
}

}  // namespace

void OnMilestone(const char* milestone) {
    const std::string m(milestone);
    if (m == "hosting") g_role.store(kHost, std::memory_order_release);
    else if (m == "joined") g_role.store(kClient, std::memory_order_release);
    else if (m == "peer-world-ready") g_peerReady.store(true, std::memory_order_release);
}

void OnFrameTail() {
    if (!Armed() || g_step == Step::Done || g_role.load(std::memory_order_acquire) == kNone) return;
    if (g_stepMs == 0) {
        g_stepMs = ::GetTickCount64();
        DC::SeenHas(kFailed);   // the first Seen read starts the history of the other peer's lines
    }
    if (IsHost() && DC::SeenHas(kFailed)) {
        GiveSettingBack();
        ui::native_pointer::Release();
        UE_LOGI("world_rules_drill: the other peer failed, so no later step runs");
        Go(Step::Done);
        return;
    }
    if (::GetTickCount64() - g_stepMs > (WaitsOnPeer(g_step) ? kPeerBoundMs : kStepBoundMs)) {
        Finish(RV::Outcome::Invalid, "timed out at step %d", static_cast<int>(g_step));
        return;
    }
    Run();
}

}  // namespace coop::dev::world_rules_drill
