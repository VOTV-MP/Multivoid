// coop/dev/nameplate_drill_style.cpp -- see coop/dev/nameplate_drill_style.h.

#include "coop/dev/nameplate_drill_style.h"

#include "coop/comms/chat_feed.h"
#include "coop/comms/chat_sync.h"
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/command_drill.h"
#include "nameplate_drill_detail.h"
#include "coop/net/session.h"
#include "coop/player/nameplate.h"
#include "coop/player/plate_style.h"
#include "coop/player/players_registry.h"
#include "ui/mod_settings/mod_settings_calls.h"
#include "ui/nameplate_compose.h"
#include "ui/pause_menu_state.h"

#include "ue_wrap/actors/vitals.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_state.h"
#include "ue_wrap/engine/widget_values.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <initializer_list>
#include <iterator>
#include <optional>
#include <string>

namespace coop::dev::nameplate_drill_style {
namespace {

namespace CF = coop::config;
namespace CR = coop::config_registry;
namespace PS = coop::plate_style;
namespace U  = ue_wrap::umg;
namespace calls = ui::mod_settings::calls;
namespace D = coop::dev::nameplate_drill::detail;

constexpr int kSlot = D::kSlot;         // the client the host reads
constexpr uint8_t kCollapsed = 1;
constexpr float kFillTolPx = 0.6f;      // the bar fill's width, in Slate units, against the health

// One entry of the walk. A preset names its own table; a custom entry takes `health` and `place` over the tokens below. The
// unknown-health entry is custom with its health row read as a value no parser knows; `layout` entries are judged by the rects of
// their lines too.
struct Entry {
    const char*    name;
    PS::PresetId   preset;
    const char*    health;
    const char*    place;
    bool           layout;
};
constexpr Entry kEntries[] = {
    {"minimal", PS::PresetId::Minimal, nullptr, nullptr, false},
    {"hud", PS::PresetId::Hud, nullptr, nullptr, false},
    {"terminal", PS::PresetId::Terminal, nullptr, nullptr, false},
    {"classic", PS::PresetId::Classic, nullptr, nullptr, false},
    {"custom", PS::PresetId::Custom, "bar", "below", false},
    {"unknown_health", PS::PresetId::Custom, "bar", "below", false},
    {"place_above", PS::PresetId::Custom, "bar", "above", true},
    {"place_below", PS::PresetId::Custom, "bar", "below", true},
    {"place_under_stats", PS::PresetId::Custom, "bar", "under_stats", true},
    {"place_stats_bar", PS::PresetId::Custom, "bar", "stats", true},
    {"place_stats", PS::PresetId::Custom, "number", "stats", true},
    {"place_stats_once_hurt", PS::PresetId::Custom, "hurt", "stats", true},
};
// The styles one pass walks, then the red's entry: the unknown-health style with the parser answering `off`.
constexpr int kStyleCount = static_cast<int>(sizeof(kEntries) / sizeof(kEntries[0]));
constexpr int kUnknown = 5;
constexpr int kRed = kStyleCount;
constexpr uint64_t kStyleBoundMs = 60000;   // from a style's rows written to its plate rebuilt, laid out, caught up and under a still head
constexpr uint64_t kHurtBoundMs = 120000;   // from the host's cue to client 1's plate showing the hurt health, its flash seen and over
// Ticks running, with client 1 in view, after which a plate that has not followed the style is a failure. The drill and the plates
// tick once each in the same frame, so by then the plates have had the row's change many times over.
constexpr int kOffSettleTicks = 30;
// Ticks the away mark may differ from the pose: the plate is written from the snapshot before this one.
constexpr int kAwayCatchUpTicks = 3;

// What custom holds in a run, before an entry's own health and place: every element on, the health a bar, the terminal face on white,
// the fixed red.
constexpr const char* kCustomTokens[] = {"terminal", "white", "1", "bar", "below", "red", "1", "1", "1", "1", "box", "1"};
static_assert(std::size(kCustomTokens) == PS::kElementCount, "a token per element");

enum class Ph { Write, Wait, Cue, Off, Back };   // Off, Back: the style Off over the first entry's plate, then that entry again

bool g_wrote = false;                   // a style row was written (StylesEnd puts them back)
bool g_cueSaid = false;
bool g_flashSeen = false;               // client 1's hurt flash was seen, so the hurt pass may wait for its end
bool g_clientDone = false;
uint64_t g_clientPollMs = 0;
Ph g_ph = Ph::Write;
int g_pass = 0;                         // 0 at the client's own health, 1 at the cue's
int g_i = 0;                            // the entry of kEntries being judged, kRed after the styles of the hurt pass
uint64_t g_phMs = 0;                    // when the phase began
std::string g_fails;                    // every failed style, one reason each
ue_wrap::CachedObjRef g_offRoot;        // the plate that stood when Off was set
uint32_t g_offShown = 0;                // its shown ticks then
int g_offTicks = 0;                     // ticks running on which the plate had not yet followed the style
int g_awayTicks = 0;                    // ticks running on which the away mark differed from the pose

bool SetRow(const CR::FailClosedEnumRow& row, const char* token) { return CF::SetValue(row, token) != CF::SetResult::Refused; }
bool SetRow(const CR::FlagRow& row, const char* token) { return CF::SetValue(row, token) != CF::SetResult::Refused; }

// The custom tokens of an entry.
void CustomTokens(const Entry& e, const char* (&out)[PS::kElementCount]) {
    for (int k = 0; k < PS::kElementCount; ++k) out[k] = kCustomTokens[k];
    out[static_cast<int>(PS::Element::Health)] = e.health;
    out[static_cast<int>(PS::Element::HealthPlace)] = e.place;
}

bool WriteCustom(const char* const (&t)[PS::kElementCount]) {
    return SetRow(CR::rows::ui_plate_name_font, t[0]) && SetRow(CR::rows::ui_plate_name_colour, t[1]) &&
           SetRow(CR::rows::ui_plate_ping, t[2]) && SetRow(CR::rows::ui_plate_health, t[3]) &&
           SetRow(CR::rows::ui_plate_health_place, t[4]) && SetRow(CR::rows::ui_plate_health_colours, t[5]) &&
           SetRow(CR::rows::ui_plate_hunger, t[6]) && SetRow(CR::rows::ui_plate_sleep, t[7]) &&
           SetRow(CR::rows::ui_plate_voice, t[8]) && SetRow(CR::rows::ui_plate_bubble, t[9]) &&
           SetRow(CR::rows::ui_plate_backdrop, t[10]) && SetRow(CR::rows::ui_plate_away, t[11]);
}

// The spec an entry expects of the rows it wrote: a preset's own table; for custom the tokens above; for the unknown-health style
// the same with Minimal's health (`hurt`), the value an unreadable health falls to. Built from valid tokens only, so the parser
// mutation the red turns on cannot move the expectation with the reading.
PS::PlateSpec Expected(int entry) {
    const Entry& e = kEntries[entry == kRed ? kUnknown : entry];
    if (e.preset != PS::PresetId::Custom) return PS::Preset(e.preset);
    const char* tokens[PS::kElementCount];
    CustomTokens(e, tokens);
    if (entry == kUnknown || entry == kRed)
        tokens[static_cast<int>(PS::Element::Health)] = PS::ElementToken(PS::Preset(PS::PresetId::Minimal), PS::Element::Health);
    return PS::FromTokens(PS::PresetId::Custom, tokens);
}

// The rows of an entry. The row refuses a value no parser knows, so neither the config layer nor mp.py's --config can hold one: the
// plate's reader is told its health row is unreadable, the state an unknown ini value leaves. The seams are set before the rows,
// whose change makes the plates read the style. False when a row refused its value.
bool WriteEntry(int entry) {
    g_wrote = true;
    g_awayTicks = 0;   // each entry has its own catch-up
    PS::DevRefuseHealthRead(entry == kUnknown || entry == kRed);
    PS::DevParseUnknownAsOff(entry == kRed);
    const Entry& e = kEntries[entry == kRed ? kUnknown : entry];
    if (!SetRow(CR::rows::ui_plate_preset, PS::PresetToken(e.preset))) return false;
    if (e.preset != PS::PresetId::Custom) return true;
    const char* tokens[PS::kElementCount];
    CustomTokens(e, tokens);
    return WriteCustom(tokens);
}

bool Why(char* why, size_t n, const char* fmt, int a = 0, int b = 0) {
    std::snprintf(why, n, fmt, a, b);
    return false;
}

// A text block's text; false when it cannot be read.
bool ReadText(void* widget, std::wstring& out) { return calls::GetText(widget, L"TextBlock", L"GetText", out); }

// The text is a whole number within `tol` of `want`.
bool NearNumber(const std::wstring& text, int want, int tol) {
    if (text.empty() || text.size() > 3) return false;
    int v = 0;
    for (const wchar_t ch : text) {
        if (ch < L'0' || ch > L'9') return false;
        v = v * 10 + (ch - L'0');
    }
    return std::abs(v - want) <= tol;
}

// A linear channel as the 8-bit sRGB value it was written from.
int SrgbByte(float lin) {
    const float c = lin <= 0.0031308f ? lin * 12.92f : 1.055f * std::pow(lin, 1.f / 2.4f) - 0.055f;
    return static_cast<int>(std::lround(std::clamp(c, 0.f, 1.f) * 255.f));
}

// The text block holds `rgb` (0xRRGGBB) within one step of 8-bit rounding.
bool HoldsColour(void* text, uint32_t rgb, bool& unread) {
    ue_wrap::FLinearColor c{};
    unread = !U::TextColour(text, c);
    if (unread) return false;
    const int got[3] = {SrgbByte(c.R), SrgbByte(c.G), SrgbByte(c.B)};
    const int want[3] = {static_cast<int>((rgb >> 16) & 0xFF), static_cast<int>((rgb >> 8) & 0xFF), static_cast<int>(rgb & 0xFF)};
    for (int i = 0; i < 3; ++i)
        if (std::abs(got[i] - want[i]) > 1) return false;
    return true;
}

void SayCue() {
    if (g_cueSaid) return;
    g_cueSaid = true;
    coop::chat_sync::QueueSend(std::string(kHurtCue));
}

std::string Label(int entry, int pass) {
    std::string s = entry == kRed ? "broken parser" : kEntries[entry].name;
    if (pass == 1) s += " at hurt health";
    return s;
}

// Whether the away mark is still on its way to the pose. A mark that cannot be read, or that stays different, is left to
// the check.
bool AwayPending(const coop::nameplate::Plate& pl, const ui::nameplate_widget::Parts& parts) {
    const std::optional<uint8_t> vis = parts.awayBox ? U::WidgetVisibility(parts.awayBox) : std::nullopt;
    if (!vis || (*vis != kCollapsed) == pl.away) {
        g_awayTicks = 0;
        return false;
    }
    return ++g_awayTicks <= kAwayCatchUpTicks;
}

// What the entry's wait still lacks, null when the event came: the plate rebuilt to the spec the rows now read, shown, caught up with
// the snapshot's health, laid out, the head still, and for the hurt pass the cue's health with the flash over and the plate in the open.
const char* Lacking(const coop::nameplate::Plate* pl, ui::nameplate_widget::Parts& parts, D::Reading& r, bool& unreadable) {
    unreadable = false;
    if (!pl) return "client 1's plate is not on screen inside the view";
    if (!ui::nameplate_widget::PartsOf(kSlot, parts)) return "client 1 has no plate widget";
    if (!(parts.spec == PS::Current())) return "the plate is not yet built to the spec the rows read";
    if (parts.shownTicks < D::kPresentedTicks) return "the plate is not yet shown";
    if (!CaughtUp(parts, pl->healthPct)) return "the plate has not caught up with the snapshot's health";
    if (AwayPending(*pl, parts)) return "the plate has not caught up with the snapshot's away state";
    if (g_pass == 1 && pl->healthPct != kHurtPct) return "the snapshot does not hold the cue's health";
    if (g_pass == 1 && (pl->flash || pl->occluded)) return "the plate's hurt flash is running or the plate is behind something";
    if (!D::HeadStill()) return "the projected head has not stood still";
    const D::Seen seen = D::ReadPlate(parts, r);
    unreadable = seen == D::Seen::Unreadable;
    return seen == D::Seen::Ok ? nullptr : unreadable ? "the plate's rect in viewport pixels could not be read" : "the plate is not yet laid out";
}

// The entry's plate has stood: judged. A failing style is logged and added to g_fails; true when the verdict is Invalid (`why`).
bool Judge(int entry, const coop::nameplate::Plate& pl, const ui::nameplate_widget::Parts& parts, const D::Reading& r, std::string& why) {
    const std::string label = Label(entry, g_pass);
    const PS::PlateSpec expected = Expected(entry);
    const int food = g_pass == 1 ? kHurtFoodPct : pl.foodPct, sleep = g_pass == 1 ? kHurtSleepPct : pl.sleepPct;
    const int tol = g_pass == 1 ? 1 : 0;
    char buf[200] = {};
    bool invalid = false;
    D::LogReading(label.c_str(), pl, r);
    if (entry == kRed) {
        // The red: the plate is of a broken parser, and the check of the plate's own elements, which judged every style above,
        // must refuse it. Asked without the rows' compare, which would refuse it before a widget is looked at.
        const bool holds = CheckElements(parts, expected, pl.healthPct, food, sleep, pl.away, invalid, buf, sizeof(buf), tol);
        if (invalid) { why = "the broken parser's plate could not be judged: " + std::string(buf); return true; }
        if (holds) {
            UE_LOGW("[NAMEPLATE-DRILL] style red FAIL: the check accepted the plate of a broken parser");
            g_fails += "the check accepts a plate with a broken parser; ";
        } else {
            UE_LOGI("[NAMEPLATE-DRILL] style red: the check refused the plate of a broken parser: %s", buf);
        }
        return false;
    }
    D::ShootNamed(std::string("nameplate_") + kEntries[entry].name + (g_pass == 1 ? "_hurt" : ""));
    const bool ok = D::JudgePosition(pl, parts, r, invalid, buf, sizeof(buf)) &&
                    Check(parts, expected, pl.healthPct, food, sleep, pl.away, invalid, buf, sizeof(buf), tol) &&
                    (g_pass == 0 || CheckColour(parts, expected, pl.healthPct, invalid, buf, sizeof(buf))) &&
                    (!kEntries[entry].layout || D::CheckLayout(parts, expected, invalid, buf, sizeof(buf)));
    if (ok) {
        UE_LOGI("[NAMEPLATE-DRILL] style %s: the plate holds what the style names", label.c_str());
        return false;
    }
    if (invalid) { why = "style " + label + ": " + buf; return true; }
    UE_LOGW("[NAMEPLATE-DRILL] style %s FAIL: %s", label.c_str(), buf);
    g_fails += label + ": " + buf + "; ";
    return false;
}

// The entry after this one, and the phase it starts.
void Advance(uint64_t now) {
    ++g_i;
    g_phMs = now;
    g_ph = Ph::Write;
    if (g_pass == 0 && g_i == kStyleCount) {
        g_pass = 1;
        g_i = 0;
        g_ph = Ph::Cue;
    }
}

// Whether client 1 has a plate on the viewport, as the engine says: the one that stood when Off was set, or whichever the slot
// holds now. False when a read failed.
bool OnViewport(bool& on) {
    on = false;
    ui::nameplate_widget::Parts held;
    void* const current = ui::nameplate_widget::PartsOf(kSlot, held) ? held.root : nullptr;
    for (void* const root : {g_offRoot.Get(), current}) {
        if (!root) continue;
        bool shown = false;
        if (!U::IsInViewport(root, shown)) return false;
        on = on || shown;
    }
    return true;
}

// Sets the style Off over the plate that stands.
Run BeginOff(const ui::nameplate_widget::Parts& parts, uint64_t now, std::string& why) {
    bool shown = false;
    if (!U::IsInViewport(parts.root, shown)) { why = "off: IsInViewport could not be read"; return Run::Invalid; }
    if (!shown) {
        why = g_fails.empty() ? "off: the plate was not on the viewport before the style Off was set" : g_fails;
        return g_fails.empty() ? Run::Invalid : Run::Fail;
    }
    g_offRoot.Set(parts.root);
    g_offShown = parts.shownTicks;
    g_offTicks = 0;
    if (!SetRow(CR::rows::ui_plate_preset, PS::PresetToken(PS::PresetId::Off))) {
        why = "off: the style row refused Off";
        return Run::Invalid;
    }
    g_ph = Ph::Off;
    g_phMs = now;
    return Run::Going;
}

// With Off set, the plate leaves the viewport: a FAIL once it has stayed for the settle ticks. Then the entry's style is written
// again. A plate that is gone proves nothing without client 1 in view, so those ticks do not count.
Run OffTick(uint64_t now, std::string& why) {
    if (D::PlateInView() && !ui::pause_menu_state::IsPauseMenuOpen()) {
        bool on = false;
        if (!OnViewport(on)) { why = "off: IsInViewport could not be read"; return Run::Invalid; }
        if (!on) {
            UE_LOGI("[NAMEPLATE-DRILL] off: the plate left the viewport; %s is set again", kEntries[g_i].name);
            if (!WriteEntry(g_i)) { why = "off: a style row refused its value for " + Label(g_i, g_pass); return Run::Invalid; }
            g_offTicks = 0;
            g_ph = Ph::Back;
            g_phMs = now;
            return Run::Going;
        }
        if (++g_offTicks >= kOffSettleTicks) {
            UE_LOGW("[NAMEPLATE-DRILL] off FAIL: the plate is still on the viewport");
            why = g_fails + "off: the plate is still on the viewport " + std::to_string(kOffSettleTicks) +
                  " ticks after the style Off was set";
            return Run::Fail;
        }
    } else {
        g_offTicks = 0;
    }
    if (now - g_phMs > kStyleBoundMs) {
        why = "off: client 1 was not in view to judge the plate within " + std::to_string(kStyleBoundMs / 1000) + " s";
        return Run::Invalid;
    }
    return Run::Going;
}

// With the style set again, the plate stands again: back on the viewport within the settle ticks, shown anew, and then judged as
// every style's plate is.
Run BackTick(uint64_t now, std::string& why) {
    const coop::nameplate::Plate* pl = D::PlateInView();
    const char* lacking = "client 1's plate is not on screen inside the view";
    if (pl && !ui::pause_menu_state::IsPauseMenuOpen()) {
        bool on = false;
        if (!OnViewport(on)) { why = "off: IsInViewport could not be read"; return Run::Invalid; }
        if (!on) {
            lacking = "the plate is not on the viewport";
            if (++g_offTicks >= kOffSettleTicks) {
                UE_LOGW("[NAMEPLATE-DRILL] off FAIL: the plate did not come back");
                why = g_fails + "off: the plate did not come back " + std::to_string(kOffSettleTicks) +
                      " ticks after the style before Off was set again";
                return Run::Fail;
            }
        } else {
            g_offTicks = 0;
            ui::nameplate_widget::Parts parts;
            D::Reading r;
            bool unreadable = false;
            lacking = Lacking(pl, parts, r, unreadable);
            if (unreadable) { why = std::string("off: ") + lacking; return Run::Invalid; }
            // The plate that stood before keeps its count, so it must have been shown anew since.
            if (!lacking && parts.root == g_offRoot.Raw() && parts.shownTicks < g_offShown + D::kPresentedTicks)
                lacking = "the plate is not yet shown again";
            if (!lacking) {
                char buf[200] = {};
                bool invalid = false;
                D::LogReading("off_back", *pl, r);
                const bool ok = D::JudgePosition(*pl, parts, r, invalid, buf, sizeof(buf)) &&
                                Check(parts, Expected(g_i), pl->healthPct, pl->foodPct, pl->sleepPct, pl->away, invalid, buf, sizeof(buf), 0);
                if (!ok) {
                    why = (invalid ? std::string() : g_fails) + "off, then " + kEntries[g_i].name + ": " + buf;
                    return invalid ? Run::Invalid : Run::Fail;
                }
                UE_LOGI("[NAMEPLATE-DRILL] off: the plate stands again under %s", kEntries[g_i].name);
                Advance(now);
                return Run::Going;
            }
        }
    }
    if (now - g_phMs > kStyleBoundMs) {
        why = std::string("off: ") + lacking + ", within " + std::to_string(kStyleBoundMs / 1000) + " s of the style set again";
        return Run::Invalid;
    }
    return Run::Going;
}

}  // namespace

bool CaughtUp(const ui::nameplate_widget::Parts& parts, int healthPct) { return parts.healthApplied == healthPct; }

bool Check(const ui::nameplate_widget::Parts& p, const PS::PlateSpec& spec, int hp, int food, int sleep, bool away, bool& invalid,
           char* why, size_t n, int statTol) {
    invalid = false;
    if (!(PS::Current() == spec)) return Why(why, n, "the style rows read as a spec the style does not name");
    return CheckElements(p, spec, hp, food, sleep, away, invalid, why, n, statTol);
}

bool CheckElements(const ui::nameplate_widget::Parts& p, const PS::PlateSpec& spec, int hp, int food, int sleep, bool away,
                   bool& invalid, char* why, size_t n, int statTol) {
    invalid = false;
    if ((p.away != nullptr) != spec.away) return Why(why, n, "the away mark is %d, the style says %d", p.away != nullptr, spec.away);
    if (p.awayBox) {
        const std::optional<uint8_t> vis = U::WidgetVisibility(p.awayBox);
        if (!vis) { invalid = true; return Why(why, n, "the away mark's visibility could not be read"); }
        if ((*vis != kCollapsed) != away)
            return Why(why, n, "the away mark shows %d, the player's pose says %d", *vis != kCollapsed, away);
    }
    if ((p.ping != nullptr) != spec.ping) return Why(why, n, "the ping element is %d, the style says %d", p.ping != nullptr, spec.ping);
    if ((p.backdrop != nullptr) != spec.backdrop)
        return Why(why, n, "the backdrop is %d, the style says %d", p.backdrop != nullptr, spec.backdrop);
    if ((p.voice != nullptr) != spec.voice) return Why(why, n, "the voice icon is %d, the style says %d", p.voice != nullptr, spec.voice);
    if ((p.foodText != nullptr) != spec.hunger)
        return Why(why, n, "the hunger row is %d, the style says %d", p.foodText != nullptr, spec.hunger);
    if ((p.sleepText != nullptr) != spec.sleep)
        return Why(why, n, "the sleep row is %d, the style says %d", p.sleepText != nullptr, spec.sleep);

    std::wstring text;
    if (p.foodText) {
        if (!ReadText(p.foodText, text)) { invalid = true; return Why(why, n, "the hunger number could not be read"); }
        if (!NearNumber(text, food, statTol)) return Why(why, n, "the hunger number is not %d", food);
    }
    if (p.sleepText) {
        if (!ReadText(p.sleepText, text)) { invalid = true; return Why(why, n, "the sleep number could not be read"); }
        if (!NearNumber(text, sleep, statTol)) return Why(why, n, "the sleep number is not %d", sleep);
    }

    const bool collapsed = p.healthBox && U::WidgetVisibility(p.healthBox).value_or(0xFF) == kCollapsed;
    switch (spec.health) {
        case PS::Health::Off:
            if (p.healthBox) return Why(why, n, "the style has no health element and the plate has one");
            return true;
        case PS::Health::Hurt:
            if (!p.healthBox) return Why(why, n, "the style shows health when hurt and the plate has no health element");
            if (hp >= 100) return collapsed ? true : Why(why, n, "the health element shows at full health (%d)", hp);
            [[fallthrough]];
        case PS::Health::Number:
            if (!p.healthText || collapsed) return Why(why, n, "the health number is not shown at %d", hp);
            if (!ReadText(p.healthText, text)) { invalid = true; return Why(why, n, "the health number could not be read"); }
            if (text != std::to_wstring(hp)) return Why(why, n, "the health number is not %d", hp);
            return true;
        case PS::Health::Sticks: {
            if (!p.healthText || collapsed) return Why(why, n, "the sticks are not shown at %d", hp);
            if (!ReadText(p.healthText, text)) { invalid = true; return Why(why, n, "the sticks could not be read"); }
            int lit = 0;
            for (const wchar_t ch : text) lit += ch == L'|';
            const int want = PS::Sticks(hp, hp > 0);
            return lit == want ? true : Why(why, n, "%d sticks are lit, the health says %d", lit, want);
        }
        case PS::Health::Bar: {
            if (!p.barFill || collapsed) return Why(why, n, "the bar is not shown at %d", hp);
            float width = 0.f;
            if (!U::SizeBoxWidthOverride(p.barFill, width)) { invalid = true; return Why(why, n, "the bar fill's width could not be read"); }
            const float scale = ui::nameplate_compose::kPlayerPlateScale * CF::ResolveFloat(CR::rows::ui_plate_size);
            const float want = static_cast<float>(hp) * 0.8f * scale;
            if (std::fabs(width - want) > kFillTolPx) {
                std::snprintf(why, n, "the bar fill is %.1f wide, %d%% of the bar is %.1f", static_cast<double>(width), hp,
                              static_cast<double>(want));
                return false;
            }
            return true;
        }
    }
    return true;
}

bool CheckColour(const ui::nameplate_widget::Parts& p, const PS::PlateSpec& spec, int hp, bool& invalid, char* why, size_t n) {
    invalid = false;
    const bool text = spec.health == PS::Health::Number || spec.health == PS::Health::Hurt || spec.health == PS::Health::Sticks;
    if (!text || !p.healthText) return true;
    const uint32_t rgb = PS::HealthRgb(spec.colours, hp);
    void* const parts[2] = {p.healthText, spec.health == PS::Health::Sticks ? p.healthClose : nullptr};
    for (void* const part : parts) {
        if (!part) continue;
        bool unread = false;
        if (HoldsColour(part, rgb, unread)) continue;
        invalid = unread;
        if (unread) std::snprintf(why, n, "the health text's colour could not be read");
        else std::snprintf(why, n, "the health text is not the style's colour #%06X at %d%%", static_cast<unsigned>(rgb), hp);
        return false;
    }
    return true;
}

Run StylesTick(uint64_t now, std::string& why) {
    if (g_phMs == 0) g_phMs = now;
    switch (g_ph) {
    case Ph::Write:
        if (!WriteEntry(g_i)) {
            why = "a style row refused its value for " + Label(g_i, g_pass);
            return Run::Invalid;
        }
        g_ph = Ph::Wait;
        g_phMs = now;
        return Run::Going;
    case Ph::Cue: {
        // The hurt health drops a tick before the flash starts, so the flash is seen, then over, before the second pass reads colours.
        SayCue();
        const coop::nameplate::Plate* pl = D::SlotPlate();
        if (pl && pl->flash) g_flashSeen = true;
        if (pl && pl->healthPct == kHurtPct && g_flashSeen && !pl->flash) {
            g_ph = Ph::Write;
            g_phMs = now;
            return Run::Going;
        }
        if (now - g_phMs > kHurtBoundMs) {
            why = "client 1's plate did not show " + std::to_string(kHurtPct) + "% health with its hurt flash seen and over within " +
                  std::to_string(kHurtBoundMs / 1000) + " s (flash " + (g_flashSeen ? "seen" : "never seen") + ")";
            return Run::Invalid;
        }
        return Run::Going;
    }
    case Ph::Wait: {
        ui::nameplate_widget::Parts parts;
        D::Reading r;
        bool unreadable = false;
        const coop::nameplate::Plate* pl = D::PlateInView();
        const char* lacking = Lacking(pl, parts, r, unreadable);
        if (unreadable) { why = "style " + Label(g_i, g_pass) + ": " + lacking; return Run::Invalid; }
        if (lacking) {
            if (now - g_phMs > kStyleBoundMs) {
                why = "style " + Label(g_i, g_pass) + ": " + lacking + ", within " + std::to_string(kStyleBoundMs / 1000) + " s";
                return Run::Invalid;
            }
            return Run::Going;
        }
        if (Judge(g_i, *pl, parts, r, why)) return Run::Invalid;
        if (g_pass == 1 && g_i == kRed) {
            if (!g_fails.empty()) { why = g_fails; return Run::Fail; }
            why = "every style judged at full health and at " + std::to_string(kHurtPct) +
                  "%, Off took the plate off the viewport and the style set again brought it back, and the check refused a broken "
                  "parser";
            return Run::Pass;
        }
        if (g_pass == 0 && g_i == 0) return BeginOff(parts, now, why);   // once, over the first style's standing plate
        Advance(now);   // after the last style of the hurt pass the entry is kRed, the one after kStyleCount
        return Run::Going;
    }
    case Ph::Off:
        return OffTick(now, why);
    case Ph::Back:
        return BackTick(now, why);
    }
    return Run::Going;
}

void StylesEnd() {
    g_offRoot.Reset();
    if (!g_wrote) return;
    g_wrote = false;
    PS::DevRefuseHealthRead(false);
    PS::DevParseUnknownAsOff(false);
    CF::ResetValue(CR::rows::ui_plate_preset);
    CF::ResetValue(CR::rows::ui_plate_name_font);
    CF::ResetValue(CR::rows::ui_plate_name_colour);
    CF::ResetValue(CR::rows::ui_plate_ping);
    CF::ResetValue(CR::rows::ui_plate_health);
    CF::ResetValue(CR::rows::ui_plate_health_place);
    CF::ResetValue(CR::rows::ui_plate_health_colours);
    CF::ResetValue(CR::rows::ui_plate_hunger);
    CF::ResetValue(CR::rows::ui_plate_sleep);
    CF::ResetValue(CR::rows::ui_plate_voice);
    CF::ResetValue(CR::rows::ui_plate_bubble);
    CF::ResetValue(CR::rows::ui_plate_backdrop);
    CF::ResetValue(CR::rows::ui_plate_away);
}

void TickClient(coop::net::Session& session) {
    if (g_clientDone) return;
    const uint64_t now = ::GetTickCount64();
    if (now - g_clientPollMs < 100) return;
    g_clientPollMs = now;
    if (!coop::dev::command_drill::ClientReady(&session)) return;
    if (static_cast<int>(coop::players::Registry::Get().LocalPeerId()) != kSlot) { g_clientDone = true; return; }
    bool seen = false;
    const std::function<void(const coop::chat_feed::RowView&)> scan = [&seen](const coop::chat_feed::RowView& r) {
        if (r.line.starts_with(kHurtCue)) seen = true;
    };
    coop::chat_feed::ForEachRow(scan);
    if (!seen) return;
    g_clientDone = true;
    namespace V = ue_wrap::vitals;
    const bool wrote = V::Write(V::Field::Health, static_cast<float>(kHurtPct)) &&
                       V::Write(V::Field::Food, static_cast<float>(kHurtFoodPct)) &&
                       V::Write(V::Field::Sleep, static_cast<float>(kHurtSleepPct));
    if (wrote)
        UE_LOGI("[NAMEPLATE-DRILL] client set its health to %d, hunger to %d and sleep to %d", kHurtPct, kHurtFoodPct, kHurtSleepPct);
    else
        UE_LOGW("[NAMEPLATE-DRILL] client could not set its health, hunger and sleep to %d, %d and %d", kHurtPct, kHurtFoodPct,
                kHurtSleepPct);
}

}  // namespace coop::dev::nameplate_drill_style
