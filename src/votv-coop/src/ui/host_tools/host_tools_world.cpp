// ui/host_tools/host_tools_world.cpp -- see ui/host_tools/host_tools_world.h. The widgets and what their clicks do are
// file-scope state and functions; the Tab at the end builds, shows and reads them.

#include "ui/host_tools/host_tools_world.h"

#include "coop/cheats/balance_readout.h"
#include "coop/cheats/cheat_request.h"
#include "coop/dev/dev_gate.h"
#include "coop/dev/force_weather.h"
#include "coop/dev/set_clock.h"
#include "coop/net/protocol.h"
#include "coop/permissions/grants_core.h"
#include "coop/session/local_grants.h"
#include "coop/text/utf8_codec.h"
#include "l10n/l10n.h"
#include "ui/host_tools/host_tools_rows.h"
#include "ui/host_tools/host_tools_tab.h"
#include "ui/native_screen.h"
#include "ui/native_text_field.h"
#include "ui/native_window_frame.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine_widget.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_click.h"

#define NOMINMAX
#include <windows.h>   // GetTickCount64

#include <cstdint>
#include <cstdio>
#include <string>

namespace ui::host_tools {
namespace {

namespace CH  = coop::cheats;
namespace FW  = coop::dev::force_weather;
namespace G   = coop::permissions::grants;
namespace LG  = coop::session::local_grants;
namespace NS  = ui::native_screen;
namespace P   = ue_wrap::profile;
namespace RK  = ui::host_tools::row_kit;
namespace SC  = coop::dev::set_clock;
namespace TF  = ui::native_text_field;
namespace U   = ue_wrap::umg;
namespace WC  = ue_wrap::widget_click;
namespace WF  = ui::native_window_frame;

constexpr float kHeaderH = 28.f, kBoxH = 30.f, kGapPx = 6.f, kSidePx = 14.f;
constexpr float kAmountW = 160.f, kDayW = 80.f, kClockW = 60.f;
constexpr int kSteps[] = {-1000, -100, 100, 1000, 10000};
constexpr int kStepCount = static_cast<int>(sizeof(kSteps) / sizeof(kSteps[0]));
constexpr int kHostMaxPoints = 1000000000;   // what the host's own act may move at once; a request has kCheatMaxPoints
constexpr int kAmountChars = 10, kDayMax = 99999, kDayChars = 5;
constexpr uint64_t kReadEveryMs = 250;

enum SectionId { kMoney, kClock, kWeather, kSections };

struct Section {
    void* header = nullptr;      // the button that folds it
    void* headerText = nullptr;
    void* holder = nullptr;      // the header and the box, collapsed for a player who has not this section
    void* box = nullptr;         // the rows, collapsed when folded
    bool folded = false;
};

struct Widgets {
    RK::Row points, preset, custom, now, set, snow;
    void* steps[kStepCount] = {};
    void* pointsText = nullptr;
    void* nowText = nullptr;
    void* add = nullptr;
    void* remove = nullptr;
    void* setButton = nullptr;
    RK::Check snowBox;
    TF::Field* amount = nullptr;
    TF::Field* day = nullptr;
    TF::Field* hour = nullptr;
    TF::Field* minute = nullptr;
};

// What the texts and widgets hold now.
struct Shown {
    std::string titles[kSections];
    std::string now;
    int32_t points = 0;
    bool pointsKnown = false;
    bool clockStands = false;
    bool seeded = false;     // the clock fields took the clock once
    int enabled = -1;        // the money buttons' enabled state, -1 never written
    int snow = -1;
};

Section g_sections[kSections];
Widgets g_w;
Shown g_shown;

std::wstring Wide(const std::string& s) { return coop::text::FromUtf8Lossy(s.data(), s.size()); }

// The points as the game's own screens group them: 12 480.
std::string Grouped(int32_t value) {
    const std::string digits = std::to_string(value < 0 ? -static_cast<int64_t>(value) : static_cast<int64_t>(value));
    std::string out;
    for (size_t i = 0; i < digits.size(); ++i) {
        if (i && (digits.size() - i) % 3 == 0) out += ' ';
        out += digits[i];
    }
    return value < 0 ? "-" + out : out;
}

// ---- the clicks ------------------------------------------------------------------------------------------------------------

void ShowHeader(int id) {
    RK::SetText(g_sections[id].headerText, (g_sections[id].folded ? "+ " : "- ") + g_shown.titles[id]);
}

void OnHeader(void* header, void*) {
    for (int i = 0; i < kSections; ++i) {
        Section& s = g_sections[i];
        if (s.header != header) continue;
        s.folded = !s.folded;
        RK::SetShown(s.box, !s.folded);
        ShowHeader(i);
    }
}

void OnStep(void* button, void*) {
    for (int i = 0; i < kStepCount; ++i)
        if (g_w.steps[i] == button && CH::CanAsk()) CH::AddPoints(kSteps[i]);
}

void Move(int sign) {
    const int amount = TF::Number(g_w.amount);
    if (amount > 0 && CH::CanAsk()) CH::AddPoints(sign * amount);
}

void OnAdd(void*, void*) { Move(1); }
void OnRemove(void*, void*) { Move(-1); }

// set_clock refuses on a connected client and clamps what it is given.
void OnSet(void*, void*) { SC::SetClock(TF::Number(g_w.day), TF::Number(g_w.hour), TF::Number(g_w.minute)); }

void PaintSnow() {
    const int snow = FW::IsSnowOn() ? 1 : 0;
    if (snow == g_shown.snow) return;
    g_shown.snow = snow;
    RK::PaintCheck(g_w.snowBox, snow != 0);
}

void OnSnow(void*, void*) {
    FW::SetSnow(!FW::IsSnowOn());
    PaintSnow();
}

// ---- the build -------------------------------------------------------------------------------------------------------------

bool BuildSection(void* column, Section& out) {
    out = Section{};
    out.holder = NS::Spawn(L"VerticalBox", column);
    void* const high = out.holder ? NS::Spawn(L"SizeBox", out.holder) : nullptr;
    void* const button = high ? NS::Spawn(P::name::ButtonClass, high) : nullptr;
    void* const ovl = button ? NS::Spawn(L"Overlay", button) : nullptr;
    if (!ovl) return false;
    NS::AddVFill(column, out.holder, 0.f, NS::kFill, NS::kTop);
    NS::AddVFill(out.holder, high, 0.f, NS::kFill, NS::kTop);
    U::SetSizeBoxHeight(high, kHeaderH);
    U::SetContent(high, button);
    if (!WF::FillImage(ovl, nullptr, NS::RowBg())) return false;
    out.headerText = NS::AddText(ovl, L"", WF::kBodyPx, NS::Accent(), NS::kJustLeft, 0.f);
    if (!out.headerText) return false;
    WF::Face(out.headerText);
    WF::Inert(out.headerText);
    U::SetSlotAlign(NS::SlotOf(out.headerText), P::off::UOverlaySlot_HAlign, P::off::UOverlaySlot_VAlign, NS::kLeft,
                    NS::kCenter);
    NS::SetSlotPadding(NS::SlotOf(out.headerText), P::off::UOverlaySlot_Padding, 10.f, 0.f, 0.f, 0.f);
    WF::Passive(ovl);
    if (!U::WrapFlat(button, ovl)) return false;
    out.header = button;
    out.box = NS::Spawn(L"VerticalBox", out.holder);
    if (!out.box) return false;
    NS::AddVFill(out.holder, out.box, 0.f, NS::kFill, NS::kTop);
    return WC::BindClicked(out.header, &OnHeader);
}

TF::Field* Number(void* controls, int chars, float width, int min, int max, const char* text) {
    TF::Field* const field = TF::Create(controls, L"", chars, width);
    if (!field) return nullptr;
    TF::SetDigits(field, min, max);
    TF::SetText(field, text);
    U::SetSizeBoxHeight(TF::Box(field), kBoxH);
    NS::SetSlotPadding(NS::SlotOf(TF::Box(field)), P::off::UHorizontalBoxSlot_Padding, kGapPx, 0.f, 0.f, 0.f);
    NS::SetHSlot(NS::SlotOf(TF::Box(field)), 0.f, NS::kRight, NS::kCenter);
    return field;
}

bool BuildMoney(void* buttonDonor) {
    void* const box = g_sections[kMoney].box;
    if (!RK::Add(box, l10n::T("Points"), std::string(), g_w.points) ||
        !RK::Add(box, l10n::T("Add or remove"), std::string(), g_w.preset) ||
        !RK::Add(box, l10n::T("Another amount"), std::string(), g_w.custom))
        return false;
    g_w.pointsText = RK::Text(g_w.points.controls, l10n::T("not available yet"), false);
    if (!g_w.pointsText) return false;
    for (int i = 0; i < kStepCount; ++i) {
        const std::string label = (kSteps[i] > 0 ? "+" : "") + std::to_string(kSteps[i]);
        g_w.steps[i] = RK::AddButton(g_w.preset.controls, buttonDonor, label, kGapPx);
        if (!g_w.steps[i] || !WC::BindClicked(g_w.steps[i], &OnStep)) return false;
    }
    const int max = coop::dev_gate::Allowed() ? kHostMaxPoints : coop::net::kCheatMaxPoints;
    g_w.amount = Number(g_w.custom.controls, kAmountChars, kAmountW, 1, max, "500");
    g_w.add = g_w.amount ? RK::AddButton(g_w.custom.controls, buttonDonor, l10n::T("Add"), kGapPx) : nullptr;
    g_w.remove = g_w.add ? RK::AddButton(g_w.custom.controls, buttonDonor, l10n::T("Remove"), kGapPx) : nullptr;
    return g_w.remove && WC::BindClicked(g_w.add, &OnAdd) && WC::BindClicked(g_w.remove, &OnRemove);
}

bool BuildClock(void* buttonDonor) {
    void* const box = g_sections[kClock].box;
    if (!RK::Add(box, l10n::T("Now"), std::string(), g_w.now) ||
        !RK::Add(box, l10n::T("Day, hour, minute"), std::string(), g_w.set))
        return false;
    g_w.nowText = RK::Text(g_w.now.controls, l10n::T("The world clock is not available yet"), false);
    g_w.day = g_w.nowText ? Number(g_w.set.controls, kDayChars, kDayW, 1, kDayMax, "1") : nullptr;
    g_w.hour = g_w.day ? Number(g_w.set.controls, 2, kClockW, 0, 23, "0") : nullptr;
    g_w.minute = g_w.hour ? Number(g_w.set.controls, 2, kClockW, 0, 59, "0") : nullptr;
    g_w.setButton = g_w.minute ? RK::AddButton(g_w.set.controls, buttonDonor, l10n::T("Set"), kGapPx) : nullptr;
    // In sight, not in a tooltip: this acts at once on the shared world.
    void* const warning = g_w.setButton
        ? NS::AddText(box, Wide(l10n::T("Jumping the day forward runs every event scheduled in between at once.")).c_str(),
                      WF::kBodyPx, NS::Amber(), NS::kJustLeft, 0.f)
        : nullptr;
    if (!warning) return false;
    WF::Face(warning);
    U::SetAutoWrapText(warning, true);
    NS::SetSlotPadding(NS::SlotOf(warning), P::off::UVerticalBoxSlot_Padding, kSidePx, 6.f, kSidePx, 10.f);
    return WC::BindClicked(g_w.setButton, &OnSet);
}

bool BuildWeather() {
    if (!RK::Add(g_sections[kWeather].box, l10n::T("Snow"), std::string(), g_w.snow) ||
        !RK::AddCheck(g_w.snow.controls, g_w.snowBox))
        return false;
    RK::SetText(g_w.snow.note, l10n::T("rain and fog are in Events, Weather"));
    return WC::BindClicked(g_w.snowBox.button, &OnSnow);
}

// ---- what it shows ---------------------------------------------------------------------------------------------------------

void ReadMoney() {
    CH::balance_readout::RequestRefresh();
    int32_t balance = 0;
    if (CH::balance_readout::Latest(&balance) && (!g_shown.pointsKnown || balance != g_shown.points)) {
        g_shown.pointsKnown = true;
        g_shown.points = balance;
        RK::SetText(g_w.pointsText, Grouped(balance));
    }
}

void ReadClock() {
    int hour = 0, minute = 0, day = 0;
    float fraction = 0.f;
    if (SC::ReadCurrent(hour, minute, day, fraction)) {
        char time[16] = {}, line[96] = {};
        std::snprintf(time, sizeof(time), "%02d:%02d", hour, minute);
        l10n::Fmt(line, sizeof(line), l10n::T("day %1$d, %2$s"), day, time);
        if (g_shown.now != line) {
            g_shown.now = line;
            RK::SetText(g_w.nowText, g_shown.now);
        }
        if (!g_shown.seeded) {
            g_shown.seeded = true;
            TF::SetText(g_w.day, std::to_string(day));
            TF::SetText(g_w.hour, std::to_string(hour));
            TF::SetText(g_w.minute, std::to_string(minute));
        }
    }
}

// Whether a request may go now: a guest's bucket refills by time.
bool ReadEnabled() {
    const bool canAsk = CH::CanAsk();
    const int enabled = canAsk ? 1 : 0;
    if (enabled != g_shown.enabled) {
        g_shown.enabled = enabled;
        for (void* button : g_w.steps) U::SetWidgetEnabled(button, canAsk);
        U::SetWidgetEnabled(g_w.add, canAsk);
        U::SetWidgetEnabled(g_w.remove, canAsk);
    }
    return canAsk;
}

class World final : public Tab {
public:
    const char* Name() const override { return L10N_MARK("World"); }
    bool Offered() const override { return coop::dev_gate::Allowed() || LG::Has(G::Projected::Cheats); }
    bool TwoPane() const override { return false; }
    bool Build(const TabParts& parts) override;
    void Show() override;
    void Hide() override;
    void Tick() override;
    void Forget() override;

private:
    void Read();

    void (*statusNote_)(const std::string&) = nullptr;   // the window's status line
    uint64_t readAt_ = 0;
};

World g_world;

bool World::Build(const TabParts& parts) {
    statusNote_ = parts.statusNote;
    g_shown.titles[kMoney] = l10n::T("Money");
    g_shown.titles[kClock] = l10n::T("Clock");
    g_shown.titles[kWeather] = l10n::T("Weather");
    for (int i = 0; i < kSections; ++i) {
        if (!BuildSection(parts.detail, g_sections[i])) return false;
        ShowHeader(i);
    }
    return BuildMoney(parts.buttonDonor) && BuildClock(parts.buttonDonor) && BuildWeather();
}

// The balance, the clock, the snow and whether a request may go are read while the tab is up: nothing announces them.
void World::Read() {
    readAt_ = ::GetTickCount64();
    ReadMoney();
    statusNote_(ReadEnabled() ? std::string()
                              : std::string(l10n::T("Not available right now: the host is not ready for another request")));
    if (!g_shown.clockStands) return;
    ReadClock();
    PaintSnow();
}

void World::Show() {
    g_shown.clockStands = coop::dev_gate::Allowed();   // or a solo game
    RK::SetShown(g_sections[kClock].holder, g_shown.clockStands);
    RK::SetShown(g_sections[kWeather].holder, g_shown.clockStands);
    Read();
}

void World::Hide() {
    for (TF::Field* field : {g_w.amount, g_w.day, g_w.hour, g_w.minute}) TF::Blur(field);
}

void World::Tick() {
    if (::GetTickCount64() - readAt_ >= kReadEveryMs) Read();
}

void World::Forget() {
    for (const Section& s : g_sections)
        if (s.header) WC::Unbind(s.header);
    for (void* button : g_w.steps)
        if (button) WC::Unbind(button);
    for (void* button : {g_w.add, g_w.remove, g_w.setButton, g_w.snowBox.button})
        if (button) WC::Unbind(button);
    for (TF::Field* field : {g_w.amount, g_w.day, g_w.hour, g_w.minute}) TF::Release(field);
    for (Section& s : g_sections) s = Section{};
    g_w = Widgets{};
    g_shown = Shown{};
    readAt_ = 0;
}

}  // namespace

Tab& WorldTab() { return g_world; }

namespace world {
namespace {

const TF::Field* FieldOf(DevField field) {
    switch (field) {
    case DevField::Amount: return g_w.amount;
    case DevField::Day:    return g_w.day;
    case DevField::Hour:   return g_w.hour;
    default:               return g_w.minute;
    }
}

}  // namespace

void* DevBox(DevField field) { return TF::Box(FieldOf(field)); }
std::string DevText(DevField field) { return TF::Text(FieldOf(field)); }
void* DevAddButton() { return g_w.add; }
void* DevRemoveButton() { return g_w.remove; }
void* DevSetButton() { return g_w.setButton; }
void* DevSnowButton() { return g_w.snowBox.button; }

void* DevStepButton(int amount) {
    for (int i = 0; i < kStepCount; ++i)
        if (kSteps[i] == amount) return g_w.steps[i];
    return nullptr;
}

bool DevShownPoints(int& points) {
    if (!g_shown.pointsKnown) return false;
    points = g_shown.points;
    return true;
}

bool DevClockShown() { return g_shown.clockStands; }
int  DevShownSnow() { return g_shown.snow; }

}  // namespace world
}  // namespace ui::host_tools
