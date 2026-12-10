#include "ui/host_window_native.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/session/session_manager.h"
#include "coop/text/utf8_codec.h"
#include "ui/host_session_settings.h"
#include "ui/input_focus.h"
#include "ui/native_screen.h"
#include "ui/native_text_field.h"
#include "ui/server_browser_native.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/save_browser.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/world/game_mode.h"
#include "ue_wrap/world/game_rules.h"

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <string>
#include <utility>
#include <vector>

namespace ui::host_window_native {
namespace {

namespace E  = ue_wrap::engine;
namespace U  = ue_wrap::umg;
namespace P  = ue_wrap::profile;
namespace NS = ui::native_screen;
namespace TF = ui::native_text_field;
namespace sm = coop::session_manager;
namespace sb = ue_wrap::save_browser;
namespace gr = ue_wrap::game_rules;

using ue_wrap::FLinearColor;

constexpr float kWindowW       = 1100.f;
constexpr float kWindowH       = 690.f;
constexpr float kRowH          = 48.f;
constexpr float kBackupRowH    = 38.f;
constexpr float kRuleCatH      = 30.f;
constexpr float kRuleRowH      = 32.f;
constexpr float kConnRowH      = 54.f;
constexpr float kPreviewSide   = 124.f;  // VOTV getShot saves a 1:1 square thumbnail
constexpr float kBorderPx      = 2.f;
constexpr float kPadPx         = 6.f;
constexpr float kLeftWeight    = 0.52f;
constexpr float kRightWeight   = 0.48f;
constexpr float kListMinH      = 360.f;
constexpr float kBackupListH   = 128.f;
constexpr float kRulesListH    = 280.f;
constexpr int   kMaxSaveRows   = 48;
constexpr int   kMaxBackupRows = 32;
constexpr int   kMaxRuleItems  = 64;
constexpr int   kTabCount      = 2;

const FLinearColor kPanel   = NS::Panel();
const FLinearColor kRowBg   = NS::RowBg();
const FLinearColor kText    = NS::Text();
const FLinearColor kAccent  = NS::Accent();
const FLinearColor kHover   = NS::Hover();
const FLinearColor kAmber   = NS::Amber();
const FLinearColor kDim     = NS::Dim();
const FLinearColor kBad     = NS::Bad();
const FLinearColor kBlack   = NS::Black();
const FLinearColor kLockBg  = NS::Srgb(0x28, 0x16, 0x16);
const FLinearColor kLockEdg = NS::Srgb(0x6E, 0x35, 0x35);
const FLinearColor kDisBg   = NS::Srgb(0x1C, 0x1C, 0x1E);
const FLinearColor kDisEdg  = NS::Srgb(0x3D, 0x3D, 0x40);

struct ConnMode { const wchar_t* title; const wchar_t* detail; };
constexpr ConnMode kConnModes[2] = {
    {L"Automatic  (recommended)", L"P2P / relay via master server, zero setup"},
    {L"Direct  (port forwarded)", L"Friends connect directly to your UDP port"},
};
constexpr int kConnCount = 2;

struct FramedRow {
    void* box  = nullptr;
    void* edge = nullptr;
    void* face = nullptr;
    void* a    = nullptr;
    void* b    = nullptr;
    void* c    = nullptr;
};

struct ModePill {
    int          ordinal  = 0;
    std::wstring label;
    bool         visible  = true;
    bool         unlocked = true;
    void*        box      = nullptr;
    void*        edge     = nullptr;
    void*        face     = nullptr;
    void*        text     = nullptr;
};

// ---- VOTV ui_gameRulesList_C categories, exact labels & unlock rules ----
enum class RuleCat { Basic = 0, Environment = 1, World = 2, Gameplay = 3, Minigames = 4, Misc = 5, Count = 6 };

constexpr const wchar_t* kRuleCatNames[static_cast<int>(RuleCat::Count)] = {
    L"Basic", L"Environment", L"World", L"Gameplay", L"Server minigames", L"Misc"
};

struct RuleMeta {
    const char*    key;
    RuleCat        cat;
    const wchar_t* display;
    int            minDays;
    bool           needAlphaFinish;
};

constexpr RuleMeta kRuleMeta[] = {
    // Basic
    {"difficulty",             RuleCat::Basic,       L"Difficulty",                      0, false},
    {"fallDamage",             RuleCat::Basic,       L"Physics damage",                  0, false},
    {"dailyTaskFine",          RuleCat::Basic,       L"Daily task fine",                 0, false},
    // Environment
    {"weeklySeason",           RuleCat::Environment, L"Change seasons weekly",           2, false},
    {"enablePermanentSeason",  RuleCat::Environment, L"Enable permanent season",         2, false},
    {"permanentSeason",        RuleCat::Environment, L"Permanent season",                2, false},
    {"daySpeedMult",           RuleCat::Environment, L"Day speed",                       0, false},
    {"permanentRain",          RuleCat::Environment, L"Permanent rain",                  7, false},
    {"permanentFog",           RuleCat::Environment, L"Permanent fog",                   7, false},
    // World
    {"foodSpoilage",           RuleCat::World,       L"Food spoiling",                   0, false},
    {"foodFatigue",            RuleCat::World,       L"Food fatigue",                    0, false},
    {"physEvents",             RuleCat::World,       L"Physics events",                  0, false},
    {"permanentBlackhole",     RuleCat::World,       L"Secret setting A",                0, true},
    // Gameplay
    {"enableLightsOut",        RuleCat::Gameplay,    L"Enable \"Lights Out\" minigames", 0, false},
    {"enableRadioTowerDecay",  RuleCat::Gameplay,    L"Enable radio tower decay",        0, false},
    {"enableCoordRadarDecay",  RuleCat::Gameplay,    L"Enable coordinate radar decay",   0, false},
    {"enableTransformerDecay", RuleCat::Gameplay,    L"Enable transformer decay",        0, false},
    {"enableHolidays",         RuleCat::Gameplay,    L"Enable seasonal events",          0, false},
    {"enableWaterFallDamage",  RuleCat::Gameplay,    L"Enable water fall damage",        0, false},
    {"bloodLoss",              RuleCat::Gameplay,    L"Enable blood loss",               0, false},
    {"enableNightmares",       RuleCat::Gameplay,    L"Enable nightmares",               0, false},
    {"enableColdSwapUpgrades", RuleCat::Gameplay,    L"Enable \"Cold Swap\"",            0, false},
    // Server minigames
    {"enableMG_math",          RuleCat::Minigames,   L"Enable \"Math\"",                 0, false},
    {"enableMG_wires",         RuleCat::Minigames,   L"Enable \"Wires\"",                0, false},
    {"enableMG_hack",          RuleCat::Minigames,   L"Enable \"Hack\"",                 0, false},
    {"enableMG_slider",        RuleCat::Minigames,   L"Enable \"Slider\"",               0, false},
    {"enableMG_maze",          RuleCat::Minigames,   L"Enable \"Maze\"",                 0, false},
    {"enableMG_pipe",          RuleCat::Minigames,   L"Enable \"Pipe\"",                 0, false},
    {"enableMG_simon",         RuleCat::Minigames,   L"Enable \"Simon\"",                0, false},
    {"enableMG_compare",       RuleCat::Minigames,   L"Enable \"BitFit\"",               0, false},
    // Misc
    {"customContent",          RuleCat::Misc,        L"Custom content",                  0, false},
    {"funnySetting",           RuleCat::Misc,        L"Funny rule",                      0, false},
    {"extremeCombat",          RuleCat::Misc,        L"Extreme combat",                  0, false},
    {"experimentalWip",        RuleCat::Misc,        L"Experimental WIP",                7, false},
    {"noGrass",                RuleCat::Misc,        L"\"Touch Grass\"",                 0, true},
};

const RuleMeta* FindRuleMeta(const std::string& key) {
    for (const RuleMeta& m : kRuleMeta) {
        if (key == m.key) return &m;
    }
    return nullptr;
}

struct RuleDisplayItem {
    bool         isHeader  = false;
    RuleCat      cat       = RuleCat::Basic;
    int          ruleIndex = -1;
    std::wstring label;
    bool         lockedProg = false;
    bool         lockedDep  = false;
    std::wstring lockHint;
};

// State (game thread only unless marked).
void* g_menu        = nullptr;
void* g_switcher    = nullptr;
void* g_root        = nullptr;
void* g_frame       = nullptr;
void* g_scrimW      = nullptr;
void* g_list        = nullptr;
void* g_backupList  = nullptr;
void* g_rulesScroll = nullptr;
void* g_modesGrid   = nullptr;
void* g_status      = nullptr;
void* g_backBtn     = nullptr;
void* g_hostBtn     = nullptr;

void* g_newWorldPanel    = nullptr;
void* g_saveInfoPanel    = nullptr;
void* g_rulesPanel       = nullptr;
void* g_previewImg       = nullptr;
void* g_previewEmpty     = nullptr;
void* g_modePreviewTitle = nullptr;
void* g_modePreviewDesc  = nullptr;
void* g_infoTitle        = nullptr;
void* g_infoMeta         = nullptr;
void* g_infoVersion      = nullptr;
void* g_backupHeading    = nullptr;
void* g_rulesHeading     = nullptr;
TF::Field* g_newNameField = nullptr;

FramedRow g_newGameRow{};
FramedRow g_tabBtns[kTabCount]{};
FramedRow g_rulesResetBtn{};
std::vector<FramedRow> g_saveRows;
std::vector<FramedRow> g_backupRows;
std::vector<FramedRow> g_ruleRows;
FramedRow g_connRows[kConnCount]{};
std::vector<ModePill> g_modePills;

bool g_catExpanded[static_cast<int>(RuleCat::Count)] = {true, true, true, true, false, true};
std::vector<RuleDisplayItem> g_ruleDisplay;
gr::UnlockProgress           g_unlock{};

std::string g_lastStatus;
bool        g_lastStatusBad = false;

int32_t g_ourIndex      = -1;
int32_t g_priorIndex    = -1;
bool    g_shown         = false;
int     g_buildAttempts = 0;

std::wstring g_selectedSlot;        // empty == New game
std::wstring g_selectedBackupSlot;  // empty == use Main slot
int          g_newMode   = 0;       // enum_gamemode ordinal (Story = 0)
int          g_connMode  = 0;
int          g_detailTab = 0;       // 0 = Overview, 1 = World settings

std::vector<gr::RuleField> g_newWorldRules;
bool                       g_newRulesLoaded = false;
std::vector<gr::RuleField> g_saveRules;
std::wstring               g_saveRulesSlot;
bool                       g_saveRulesDirty = false;
std::wstring               g_previewLoadedSlot;

std::wstring g_conflictWarnedSlot;
std::string  g_conflictLine;

int  g_hoverRow        = -2;  // -2 none, -1 New game, >=0 save
int  g_hoverBackup     = -1;
int  g_hoverRule       = -1;
int  g_hoverConn       = -1;
int  g_hoverMode       = -1;
int  g_hoverTab        = -1;
bool g_hoverRulesReset = false;

int g_visibleSaves   = 0;
int g_visibleBackups = 0;
int g_visibleRules   = 0;

NS::HoverTracker g_hover;
NS::HoverTracker g_backupHover;
NS::HoverTracker g_rulesHover;
NS::FitProbe     g_fit("host_window_native", kWindowH);

bool g_prevLmb = false, g_lmbPrimed = false;
bool g_prevEsc = false, g_escPrimed = false;

std::vector<sb::SaveInfo> g_saves;
uint64_t g_savesRev = 0;

std::atomic<uint64_t> g_wantOpenMs{0};
std::atomic<bool>     g_wantClose{false};
constexpr uint64_t kIntentTtlMs = 20000;

std::wstring Widen(const std::string& s) {
    return coop::text::FromUtf8Lossy(s.data(), s.size());
}

std::string Narrow(const std::wstring& w) {
    return coop::text::ToUtf8(w);
}

void ReleaseFields() {
    TF::Release(g_newNameField);
    g_newNameField = nullptr;
}

int SlotIndex() {
    if (g_selectedSlot.empty()) return -1;
    for (size_t i = 0; i < g_saves.size(); ++i)
        if (g_saves[i].slot == g_selectedSlot) return static_cast<int>(i);
    return -1;
}

void SetText(void* block, const std::wstring& t, const FLinearColor& col) {
    if (!block) return;
    E::SetWidgetText(block, t.c_str());
    E::SetTextBlockColorDispatch(block, col);
}

const sb::SaveInfo* ActiveTargetSave(const sb::SaveInfo& parent) {
    if (!g_selectedBackupSlot.empty()) {
        for (const sb::SaveInfo& b : parent.backups) {
            if (b.slot == g_selectedBackupSlot) return &b;
        }
    }
    return &parent;
}

// Only real saveable campaign/sandbox modes (never Tutorial=2 or Custom=3).
constexpr int kHostableModeOrder[] = {0, 1, 4, 6, 5, 7};

const wchar_t* ModeButtonPropName(int ord) {
    switch (ord) {
        case 0: return L"button_g_storyMode";
        case 1: return L"button_g_infinite";
        case 4: return L"button_g_sandbox";
        case 5: return L"button_g_halloween";
        case 6: return L"button_g_ambience";
        case 7: return L"button_g_solar";
        default: return nullptr;
    }
}

const wchar_t* ModeDescription(int ord) {
    switch (ord) {
        case 0: return L"Main campaign: story events, random events, anomalies and progression.";
        case 1: return L"Endless mode with random events and special locations, no story ending.";
        case 4: return L"Sandbox: spawn menu, flight and cheats enabled (contains spoilers).";
        case 5: return L"Seasonal Halloween mode: permanent night, pumpkins and spooky hazards.";
        case 6: return L"Ambience: calm space scanning without scary signals or random events.";
        case 7: return L"Solar survival: permanent Bad Sun by day and dangerous nights.";
        default: return L"World mode.";
    }
}

void QueryModeAvailability(void* switcher, int ord, bool& outVisible, bool& outUnlocked) {
    void* gmUi = switcher ? NS::SwitcherChild(switcher, L"ui_gamemode_C") : nullptr;
    const wchar_t* prop = ModeButtonPropName(ord);
    void* btn = (gmUi && prop) ? NS::DonorField(gmUi, prop) : nullptr;
    if (btn) {
        const uint8_t vis = U::WidgetVisibility(btn);
        outVisible  = (vis == 0 || vis == 3 || vis == 4);
        outUnlocked = outVisible && U::WidgetIsEnabled(btn);
    } else {
        outVisible  = (ord != 5 && ord != 7);
        outUnlocked = (ord == ue_wrap::game_mode::kStory);
    }
    if (ord == ue_wrap::game_mode::kStory) {
        outVisible  = true;
        outUnlocked = true;
    }
}

void RefreshModeAvailability(void* switcher) {
    for (ModePill& p : g_modePills) {
        bool vis = true;
        QueryModeAvailability(switcher, p.ordinal, vis, p.unlocked);
    }
    bool currentValid = false;
    for (const ModePill& p : g_modePills) {
        if (p.ordinal == g_newMode && p.visible && p.unlocked) {
            currentValid = true;
            break;
        }
    }
    if (!currentValid) {
        g_newMode = ue_wrap::game_mode::kStory;
        for (const ModePill& p : g_modePills) {
            if (p.visible && p.unlocked) {
                g_newMode = p.ordinal;
                break;
            }
        }
    }
}

FramedRow BuildFramedRow(void* parent, float heightPx, float wA, float wB, float wC,
                         int32_t fontA, int32_t fontSub, uint8_t alignC, float gapPx) {
    FramedRow r{};
    r.box = NS::Spawn(L"SizeBox", parent);
    if (!r.box) return r;
    U::SetSizeBoxHeight(r.box, heightPx);
    E::SetWidgetVisibility(r.box, 0);

    void* ovl = NS::AddFramedBox(r.box, kRowBg, kBorderPx);
    void* hb  = ovl ? NS::Spawn(L"HorizontalBox", ovl) : nullptr;
    if (!ovl || !hb) return FramedRow{};

    if (void* s = U::AddChild(ovl, hb)) {
        U::SetSlotAlign(s, P::off::UOverlaySlot_HAlign, P::off::UOverlaySlot_VAlign, NS::kFill, NS::kCenter);
        NS::SetSlotPadding(s, P::off::UOverlaySlot_Padding, 10.f, 0.f, 10.f, 0.f);
    }

    r.a = NS::AddText(hb, L"", fontA, kText, NS::kJustLeft, wA);
    if (r.a) U::SetClipping(r.a, 1);
    if (wB > 0.f) {
        r.b = NS::AddText(hb, L"", fontSub, kDim, (wC <= 0.f) ? alignC : NS::kJustLeft, wB);
        if (r.b) U::SetClipping(r.b, 1);
    }
    if (wC > 0.f) {
        r.c = NS::AddText(hb, L"", fontSub, kDim, alignC, wC);
        if (r.c) U::SetClipping(r.c, 1);
    }

    U::SetContent(r.box, ovl);
    NS::FramedParts fp{};
    if (!NS::FramedBoxParts(ovl, fp) || !r.a) return FramedRow{};
    r.edge = fp.edge;
    r.face = fp.face;

    if (void* s = U::AddChild(parent, r.box)) {
        if (gapPx > 0.f) U::SetSlotPaddingLive(s, 0.f, 0.f, 0.f, gapPx);
    }
    return r;
}

FramedRow BuildCenteredPill(void* parent, float heightPx, const wchar_t* label, int32_t fontPx) {
    FramedRow r{};
    r.box = NS::Spawn(L"SizeBox", parent);
    if (!r.box) return r;
    U::SetSizeBoxHeight(r.box, heightPx);
    E::SetWidgetVisibility(r.box, 0);

    void* ovl = NS::AddFramedBox(r.box, kRowBg, kBorderPx);
    r.a = ovl ? NS::AddText(ovl, label, fontPx, kText, NS::kJustCenter, 0.f) : nullptr;
    if (!ovl || !r.a) return FramedRow{};
    U::SetClipping(r.a, 1);
    if (void* ts = NS::SlotOf(r.a))
        U::SetSlotAlign(ts, P::off::UOverlaySlot_HAlign, P::off::UOverlaySlot_VAlign, NS::kCenter, NS::kCenter);

    U::SetContent(r.box, ovl);
    NS::FramedParts fp{};
    if (!NS::FramedBoxParts(ovl, fp)) return FramedRow{};
    r.edge = fp.edge;
    r.face = fp.face;
    return r;
}

FramedRow BuildStackedCard(void* parent, float heightPx, float gapPx) {
    FramedRow r{};
    r.box = NS::Spawn(L"SizeBox", parent);
    if (!r.box) return r;
    U::SetSizeBoxHeight(r.box, heightPx);
    E::SetWidgetVisibility(r.box, 0);

    void* ovl = NS::AddFramedBox(r.box, kRowBg, kBorderPx);
    void* vb  = ovl ? NS::Spawn(L"VerticalBox", ovl) : nullptr;
    if (!ovl || !vb) return FramedRow{};

    if (void* s = U::AddChild(ovl, vb)) {
        U::SetSlotAlign(s, P::off::UOverlaySlot_HAlign, P::off::UOverlaySlot_VAlign, NS::kFill, NS::kCenter);
        NS::SetSlotPadding(s, P::off::UOverlaySlot_Padding, 10.f, 4.f, 10.f, 4.f);
    }

    r.a = NS::AddText(vb, L"", 16, kText, NS::kJustLeft, 0.f);
    r.b = NS::AddText(vb, L"", 13, kDim,  NS::kJustLeft, 0.f);
    if (r.a) U::SetClipping(r.a, 1);
    if (r.b) U::SetClipping(r.b, 1);

    U::SetContent(r.box, ovl);
    NS::FramedParts fp{};
    if (!NS::FramedBoxParts(ovl, fp) || !r.a || !r.b) return FramedRow{};
    r.edge = fp.edge;
    r.face = fp.face;

    if (void* s = U::AddChild(parent, r.box)) {
        if (gapPx > 0.f) U::SetSlotPaddingLive(s, 0.f, 0.f, 0.f, gapPx);
    }
    return r;
}

void PaintRow(const FramedRow& r, bool selected, bool hovered, bool badC = false,
              bool accentA = false, bool accentB = false) {
    if (!r.box) return;
    NS::ApplySelectableSkin(r.face, r.edge, hovered, selected);
    const bool lit = NS::PointerLit(hovered, selected);
    const FLinearColor main = lit ? kHover : (selected ? kAmber : (accentA ? kAccent : kText));
    const FLinearColor sub  = lit ? kHover : (accentB ? kAmber : kDim);
    if (r.a) E::SetTextBlockColorDispatch(r.a, main);
    if (r.b) E::SetTextBlockColorDispatch(r.b, sub);
    if (r.c) E::SetTextBlockColorDispatch(r.c, badC ? kBad : sub);
}

void PaintModePills() {
    for (size_t i = 0; i < g_modePills.size(); ++i) {
        const ModePill& p = g_modePills[i];
        if (!p.box || !p.visible) continue;
        if (!p.unlocked) {
            if (p.face) U::SetImageTint(p.face, kDisBg);
            if (p.edge) U::SetImageTint(p.edge, kDisEdg);
            if (p.text) {
                E::SetWidgetText(p.text, p.label.c_str());
                E::SetTextBlockColorDispatch(p.text, kDim);
            }
            continue;
        }
        const bool sel = (p.ordinal == g_newMode);
        const bool hov = (static_cast<int>(i) == g_hoverMode);
        NS::ApplySelectableSkin(p.face, p.edge, hov, sel);
        const bool lit = NS::PointerLit(hov, sel);
        if (p.text) {
            E::SetWidgetText(p.text, p.label.c_str());
            E::SetTextBlockColorDispatch(p.text, sel ? kAmber : (lit ? kHover : kText));
        }
    }
}

std::vector<gr::RuleField>& ActiveRuleVector() {
    return (SlotIndex() < 0) ? g_newWorldRules : g_saveRules;
}

void EnsureActiveRulesLoaded() {
    if (SlotIndex() < 0) {
        if (!g_newRulesLoaded) {
            g_newRulesLoaded = gr::ReadDefaultSavedRules(g_newWorldRules);
        }
        return;
    }
    const sb::SaveInfo& parent = g_saves[static_cast<size_t>(SlotIndex())];
    const sb::SaveInfo* target = ActiveTargetSave(parent);
    if (g_saveRulesSlot != target->slot) {
        if (!sb::ReadSlotRules(target->slot, g_saveRules)) {
            gr::ReadDefaultSavedRules(g_saveRules);
        }
        g_saveRulesSlot = target->slot;
        g_saveRulesDirty = false;
    }
}

void BuildRuleDisplayItems() {
    g_ruleDisplay.clear();
    const std::vector<gr::RuleField>& rules = ActiveRuleVector();

    bool permSeasonEnabled = false;
    for (const gr::RuleField& rf : rules) {
        if (rf.key == "enablePermanentSeason") {
            permSeasonEnabled = rf.bval;
            break;
        }
    }

    constexpr int nCats = static_cast<int>(RuleCat::Count);
    std::vector<int> byCat[nCats];
    std::vector<bool> placed(rules.size(), false);

    for (const RuleMeta& m : kRuleMeta) {
        for (size_t i = 0; i < rules.size(); ++i) {
            if (placed[i] || rules[i].key != m.key) continue;
            byCat[static_cast<int>(m.cat)].push_back(static_cast<int>(i));
            placed[i] = true;
            break;
        }
    }
    for (size_t i = 0; i < rules.size(); ++i) {
        if (placed[i] || rules[i].key == "config") continue;
        byCat[static_cast<int>(RuleCat::Misc)].push_back(static_cast<int>(i));
    }

    for (int c = 0; c < nCats; ++c) {
        if (byCat[c].empty()) continue;
        RuleDisplayItem hdr;
        hdr.isHeader = true;
        hdr.cat      = static_cast<RuleCat>(c);
        hdr.label    = std::wstring(g_catExpanded[c] ? L"v  " : L">  ") + kRuleCatNames[c];
        g_ruleDisplay.push_back(std::move(hdr));

        if (!g_catExpanded[c]) continue;

        for (int idx : byCat[c]) {
            const gr::RuleField& rf = rules[static_cast<size_t>(idx)];
            const RuleMeta* m = FindRuleMeta(rf.key);
            RuleDisplayItem it;
            it.isHeader  = false;
            it.cat       = static_cast<RuleCat>(c);
            it.ruleIndex = idx;
            it.label     = m ? std::wstring(m->display) : Widen(rf.label);

            if (m) {
                if (m->needAlphaFinish && !g_unlock.alphaFinish) {
                    it.lockedProg = true;
                    it.lockHint   = L"Locked";
                } else if (m->minDays > 0 && g_unlock.maxDays < m->minDays) {
                    it.lockedProg = true;
                    it.lockHint   = L"Day " + std::to_wstring(m->minDays);
                }
            }
            if (!it.lockedProg && rf.key == "permanentSeason" && !permSeasonEnabled) {
                it.lockedDep = true;
            }
            g_ruleDisplay.push_back(std::move(it));
        }
    }
}

void SyncRulesListUi() {
    if (g_detailTab != 1) return;
    gr::ReadUnlockProgress(g_unlock);
    EnsureActiveRulesLoaded();
    BuildRuleDisplayItems();
    const std::vector<gr::RuleField>& rules = ActiveRuleVector();

    if (g_rulesHeading) {
        if (SlotIndex() < 0) {
            SetText(g_rulesHeading, L"WORLD SETTINGS (NEW)", kAccent);
        } else {
            const std::wstring suffix = g_saveRulesDirty ? L"  *" : L"";
            SetText(g_rulesHeading, L"WORLD SETTINGS" + suffix, kAccent);
        }
    }

    const int want = static_cast<int>(g_ruleDisplay.size()) > kMaxRuleItems
                         ? kMaxRuleItems : static_cast<int>(g_ruleDisplay.size());
    g_visibleRules = want;
    while (static_cast<int>(g_ruleRows.size()) < want) {
        g_ruleRows.push_back(BuildFramedRow(g_rulesScroll, kRuleRowH, 0.62f, 0.38f, 0.f,
                                            14, 13, NS::kJustRight, NS::kListGapPx));
    }

    for (int i = 0; i < static_cast<int>(g_ruleRows.size()); ++i) {
        const bool live = i < want;
        E::SetWidgetVisibility(g_ruleRows[static_cast<size_t>(i)].box, live ? 0 : 1);
        if (!live) continue;
        const RuleDisplayItem& item = g_ruleDisplay[static_cast<size_t>(i)];
        const FramedRow& row = g_ruleRows[static_cast<size_t>(i)];

        if (item.isHeader) {
            U::SetSizeBoxHeight(row.box, kRuleCatH);
            SetText(row.a, item.label, kAccent);
            SetText(row.b, L"", kDim);
            continue;
        }

        U::SetSizeBoxHeight(row.box, kRuleRowH);
        const gr::RuleField& rf = rules[static_cast<size_t>(item.ruleIndex)];
        SetText(row.a, L"  " + item.label, item.lockedProg || item.lockedDep ? kDim : kText);

        std::wstring val;
        if (rf.kind == gr::Kind::Bool) {
            val = rf.bval ? L"ON" : L"OFF";
        } else if (rf.kind == gr::Kind::Enum) {
            val = rf.valueName.empty() ? (L"#" + std::to_wstring(rf.ival)) : Widen(rf.valueName);
        } else {
            wchar_t buf[32];
            std::swprintf(buf, 32, L"[-]  %.1fx  [+]", rf.fval);
            val = buf;
        }
        if (item.lockedProg && !item.lockHint.empty()) {
            val += L"  [" + item.lockHint + L"]";
        }
        SetText(row.b, val, item.lockedProg ? kBad : (item.lockedDep ? kDim : kAmber));
    }
}

void RepaintAll() {
    for (int i = 0; i < kTabCount; ++i) {
        PaintRow(g_tabBtns[i], g_detailTab == i, g_hoverTab == i, false, false, false);
    }
    PaintRow(g_rulesResetBtn, false, g_hoverRulesReset, false, false, false);

    PaintRow(g_newGameRow, g_selectedSlot.empty(), g_hoverRow == -1, false, /*accentA=*/true);

    const int selIdx = SlotIndex();
    for (int i = 0; i < g_visibleSaves && i < static_cast<int>(g_saveRows.size()); ++i) {
        const bool sel = (selIdx == i);
        const bool hov = (g_hoverRow == i);
        const bool bad = (i < static_cast<int>(g_saves.size())) && g_saves[static_cast<size_t>(i)].versionConflict;
        PaintRow(g_saveRows[static_cast<size_t>(i)], sel, hov, bad, false);
    }

    if (selIdx >= 0 && selIdx < static_cast<int>(g_saves.size())) {
        const sb::SaveInfo& parent = g_saves[static_cast<size_t>(selIdx)];
        for (int i = 0; i < g_visibleBackups && i < static_cast<int>(g_backupRows.size()); ++i) {
            bool sel = false;
            bool bad = false;
            if (i == 0) {
                sel = g_selectedBackupSlot.empty();
                bad = parent.versionConflict;
            } else {
                const size_t bIdx = static_cast<size_t>(i - 1);
                if (bIdx < parent.backups.size()) {
                    sel = (g_selectedBackupSlot == parent.backups[bIdx].slot);
                    bad = parent.backups[bIdx].versionConflict;
                }
            }
            PaintRow(g_backupRows[static_cast<size_t>(i)], sel, g_hoverBackup == i, bad, i == 0);
        }
    }

    const std::vector<gr::RuleField>& rules = ActiveRuleVector();
    for (int i = 0; i < g_visibleRules && i < static_cast<int>(g_ruleRows.size()); ++i) {
        const FramedRow& row = g_ruleRows[static_cast<size_t>(i)];
        if (i >= static_cast<int>(g_ruleDisplay.size())) continue;
        const RuleDisplayItem& item = g_ruleDisplay[static_cast<size_t>(i)];
        const bool hov = (g_hoverRule == i);

        if (item.isHeader) {
            if (row.face) U::SetImageTint(row.face, hov ? NS::Srgb(0x2F, 0x28, 0x22) : kBlack);
            if (row.edge) U::SetImageTint(row.edge, hov ? kHover : NS::Border());
            if (row.a) E::SetTextBlockColorDispatch(row.a, hov ? kHover : kAccent);
            continue;
        }
        if (item.lockedProg) {
            if (row.face) U::SetImageTint(row.face, kLockBg);
            if (row.edge) U::SetImageTint(row.edge, kLockEdg);
            if (row.a) E::SetTextBlockColorDispatch(row.a, kDim);
            if (row.b) E::SetTextBlockColorDispatch(row.b, kBad);
            continue;
        }
        if (item.lockedDep) {
            if (row.face) U::SetImageTint(row.face, kDisBg);
            if (row.edge) U::SetImageTint(row.edge, kDisEdg);
            if (row.a) E::SetTextBlockColorDispatch(row.a, kDim);
            if (row.b) E::SetTextBlockColorDispatch(row.b, kDim);
            continue;
        }

        bool activeVal = false;
        if (item.ruleIndex >= 0 && item.ruleIndex < static_cast<int>(rules.size())) {
            const gr::RuleField& rf = rules[static_cast<size_t>(item.ruleIndex)];
            activeVal = (rf.kind != gr::Kind::Bool) || rf.bval;
        }
        PaintRow(row, false, hov, false, false, activeVal);
    }

    for (int i = 0; i < kConnCount; ++i) {
        PaintRow(g_connRows[i], g_connMode == i, g_hoverConn == i, false, false);
    }

    PaintModePills();
}

void DropConflictWarning() {
    g_conflictWarnedSlot.clear();
    g_conflictLine.clear();
}

void SyncPreviewImage(const sb::SaveInfo* target) {
    if (!target) {
        g_previewLoadedSlot.clear();
        if (g_previewImg) {
            U::SetImageTexture(g_previewImg, nullptr, false);
            E::SetWidgetVisibility(g_previewImg, 1);
        }
        if (g_previewEmpty) E::SetWidgetVisibility(g_previewEmpty, 0);
        return;
    }
    if (g_previewLoadedSlot == target->slot) return;
    g_previewLoadedSlot = target->slot;

    std::vector<uint8_t> bytes;
    void* tex = nullptr;
    if (sb::ReadSlotPreview(target->slot, bytes) && !bytes.empty()) {
        tex = U::CreateTextureFromImageBytes(bytes.data(), bytes.size());
    }
    if (tex && g_previewImg) {
        U::SetImageTexture(g_previewImg, tex, false);
        E::SetWidgetVisibility(g_previewImg, 0);
        if (g_previewEmpty) E::SetWidgetVisibility(g_previewEmpty, 1);
    } else {
        if (g_previewImg) {
            U::SetImageTexture(g_previewImg, nullptr, false);
            E::SetWidgetVisibility(g_previewImg, 1);
        }
        if (g_previewEmpty) E::SetWidgetVisibility(g_previewEmpty, 0);
    }
}

void SyncModePreviewCard() {
    const wchar_t* mName = ue_wrap::game_mode::Name(g_newMode);
    if (g_modePreviewTitle) {
        SetText(g_modePreviewTitle, std::wstring(L"Mode: ") + (mName ? mName : L"Story"), kAmber);
    }
    if (g_modePreviewDesc) {
        SetText(g_modePreviewDesc, ModeDescription(g_newMode), kDim);
    }
}

void SyncRightPanelDetails() {
    const int selIdx = SlotIndex();
    const bool isNew = (selIdx < 0);
    const bool showRules = (g_detailTab == 1);

    if (g_newWorldPanel) E::SetWidgetVisibility(g_newWorldPanel, (!showRules && isNew)  ? 0 : 1);
    if (g_saveInfoPanel) E::SetWidgetVisibility(g_saveInfoPanel, (!showRules && !isNew) ? 0 : 1);
    if (g_rulesPanel)    E::SetWidgetVisibility(g_rulesPanel,    showRules              ? 0 : 1);

    if (showRules) {
        TF::Blur(g_newNameField);
        SyncRulesListUi();
        return;
    }

    if (isNew) {
        g_visibleBackups = 0;
        g_hoverBackup = -1;
        g_backupHover.Reset();
        SyncPreviewImage(nullptr);
        SyncModePreviewCard();
        return;
    }

    TF::Blur(g_newNameField);
    const sb::SaveInfo& parent = g_saves[static_cast<size_t>(selIdx)];
    const sb::SaveInfo* active = ActiveTargetSave(parent);

    SyncPreviewImage(active);

    std::wstring title = parent.displayName.empty() ? parent.slot : parent.displayName;
    if (active->isBackup) {
        title += L"  [" + (active->backupLabel.empty() ? L"Backup" : active->backupLabel) + L"]";
    }
    SetText(g_infoTitle, title, kAccent);

    wchar_t metaBuf[256];
    std::swprintf(metaBuf, 256, L"%ls  |  Day %d\n%d pts  |  HP %.0f/%.0f",
                  active->modeLabel.empty() ? L"Unknown" : active->modeLabel.c_str(),
                  active->day, active->points, active->health, active->maxHealth);
    SetText(g_infoMeta, metaBuf, kText);

    if (active->versionConflict) {
        const std::wstring ver = active->version.empty() ? L"unknown" : active->version;
        SetText(g_infoVersion, L"Version mismatch:\nsave " + ver + L" != game " + sb::GameVersion(), kBad);
    } else {
        const std::wstring ver = active->version.empty() ? L"unknown" : active->version;
        SetText(g_infoVersion, L"Version: " + ver + L" (ok)", kDim);
    }

    const int totalEntries = 1 + static_cast<int>(parent.backups.size());
    const int want = totalEntries > kMaxBackupRows ? kMaxBackupRows : totalEntries;
    g_visibleBackups = want;
    while (static_cast<int>(g_backupRows.size()) < want) {
        g_backupRows.push_back(BuildFramedRow(g_backupList, kBackupRowH, 0.54f, 0.21f, 0.25f,
                                              14, 13, NS::kJustRight, NS::kListGapPx));
    }

    wchar_t hdr[64];
    std::swprintf(hdr, 64, L"BACKUPS (%zu)", parent.backups.size());
    SetText(g_backupHeading, hdr, kAccent);

    bool foundSelectedBackup = g_selectedBackupSlot.empty();
    for (int i = 0; i < static_cast<int>(g_backupRows.size()); ++i) {
        const bool live = i < want;
        E::SetWidgetVisibility(g_backupRows[static_cast<size_t>(i)].box, live ? 0 : 1);
        if (!live) continue;
        const FramedRow& row = g_backupRows[static_cast<size_t>(i)];
        if (i == 0) {
            const std::wstring label = parent.isBackup ? L"[Selected]" : L"[Main] Current save";
            SetText(row.a, label, kText);
            SetText(row.b, L"day " + std::to_wstring(parent.day), kDim);
            SetText(row.c, std::to_wstring(parent.points) + L" pts", kDim);
        } else {
            const sb::SaveInfo& b = parent.backups[static_cast<size_t>(i - 1)];
            if (b.slot == g_selectedBackupSlot) foundSelectedBackup = true;
            SetText(row.a, b.backupLabel.empty() ? b.slot : b.backupLabel, kText);
            SetText(row.b, L"day " + std::to_wstring(b.day), kDim);
            SetText(row.c, b.versionConflict ? (b.version.empty() ? L"unk!" : b.version)
                                             : (std::to_wstring(b.points) + L" pts"),
                    b.versionConflict ? kBad : kDim);
        }
    }
    if (!foundSelectedBackup) g_selectedBackupSlot.clear();
}

bool BuildScreen(void* switcher) {
    void* saveSlots = NS::SwitcherChild(switcher, L"ui_saveSlots_C");
    void* backDonor = NS::DonorField(saveSlots, L"button_back");
    if (!backDonor) {
        if (++g_buildAttempts == 15)
            UE_LOGE("host_window_native: ui_saveSlots_C.button_back absent after %d attempts", g_buildAttempts);
        return false;
    }

    NS::WindowShell shell;
    if (!NS::BuildWindowShell(switcher, kWindowW, kWindowH, L"Multivoid  -  Host Game", shell))
        return false;
    void* col = shell.column;
    g_frame   = shell.box;
    g_scrimW  = shell.scrim;

    void* body = NS::Spawn(L"HorizontalBox", col);
    if (!body) return false;
    NS::AddVFill(col, body, 1.f, NS::kFill, NS::kFill);

    // ---- Left column: + New game + framed saves list ----
    void* leftCol = NS::Spawn(L"VerticalBox", body);
    if (!leftCol) return false;
    if (void* s = NS::AddHFill(body, leftCol, kLeftWeight, NS::kFill, NS::kFill))
        NS::SetSlotPadding(s, P::off::UHorizontalBoxSlot_Padding, 0.f, 0.f, 8.f, 0.f);

    NS::AddText(leftCol, L"WORLD", 16, kAccent, NS::kJustLeft, 0.f);

    g_newGameRow = BuildFramedRow(leftCol, kRowH, 0.48f, 0.52f, 0.f, 18, 14, NS::kJustRight, 4.f);
    if (!g_newGameRow.box) return false;
    SetText(g_newGameRow.a, L"+  New game", kAccent);
    SetText(g_newGameRow.b, L"Create fresh world", kDim);

    void* listBox = NS::Spawn(L"SizeBox", leftCol);
    void* listOvl = listBox ? NS::AddFramedBox(listBox, kPanel, kBorderPx) : nullptr;
    g_list = listOvl ? NS::Spawn(L"ScrollBox", listOvl) : nullptr;
    if (!listBox || !listOvl || !g_list) return false;
    U::SetSizeBoxHeight(listBox, kListMinH);
    NS::StyleScrollBox(g_list);
    if (void* s = U::AddChild(listOvl, g_list)) {
        U::SetSlotAlign(s, P::off::UOverlaySlot_HAlign, P::off::UOverlaySlot_VAlign, NS::kFill, NS::kFill);
        NS::SetSlotPadding(s, P::off::UOverlaySlot_Padding,
                           NS::kNativeRingPx, NS::kNativeRingPx, NS::kNativeRingPx, NS::kNativeRingPx);
    }
    U::SetContent(listBox, listOvl);
    NS::AddVFill(leftCol, listBox, 1.f, NS::kFill, NS::kFill);

    // ---- Right column: tabs + details/backups/settings + connection mode ----
    void* rightCol = NS::Spawn(L"VerticalBox", body);
    if (!rightCol) return false;
    NS::AddHFill(body, rightCol, kRightWeight, NS::kFill, NS::kFill);

    void* detailFrame = NS::AddFramedBox(rightCol, kPanel, kBorderPx);
    void* detailCol   = detailFrame ? NS::Spawn(L"VerticalBox", detailFrame) : nullptr;
    if (!detailFrame || !detailCol) return false;
    if (void* s = U::AddChild(detailFrame, detailCol)) {
        U::SetSlotAlign(s, P::off::UOverlaySlot_HAlign, P::off::UOverlaySlot_VAlign, NS::kFill, NS::kFill);
        NS::SetSlotPadding(s, P::off::UOverlaySlot_Padding, 10.f, 8.f, 10.f, 8.f);
    }
    if (void* s = NS::AddVFill(rightCol, detailFrame, 1.f, NS::kFill, NS::kFill))
        NS::SetSlotPadding(s, P::off::UVerticalBoxSlot_Padding, 0.f, 0.f, 0.f, 6.f);

    // Sub-panel header tabs: [ Overview ] [ World settings ]
    void* tabRow = NS::Spawn(L"HorizontalBox", detailCol);
    if (!tabRow) return false;
    if (void* s = NS::AddVFill(detailCol, tabRow, 0.f, NS::kFill, NS::kTop))
        NS::SetSlotPadding(s, P::off::UVerticalBoxSlot_Padding, 0.f, 0.f, 0.f, 8.f);
    const wchar_t* kTabLabels[kTabCount] = {L"Overview", L"World settings"};
    for (int i = 0; i < kTabCount; ++i) {
        g_tabBtns[i] = BuildCenteredPill(tabRow, 30.f, kTabLabels[i], 14);
        if (!g_tabBtns[i].box) return false;
        if (void* ts = NS::AddHFill(tabRow, g_tabBtns[i].box, 1.f, NS::kFill, NS::kCenter))
            NS::SetSlotPadding(ts, P::off::UHorizontalBoxSlot_Padding, 0.f, 0.f, i == 0 ? 4.f : 0.f, 0.f);
    }

    // Sub-panel A: New Game config (Overview tab)
    g_newWorldPanel = NS::Spawn(L"VerticalBox", detailCol);
    if (!g_newWorldPanel) return false;
    NS::AddVFill(detailCol, g_newWorldPanel, 1.f, NS::kFill, NS::kFill);
    NS::AddText(g_newWorldPanel, L"NEW WORLD", 15, kAccent, NS::kJustLeft, 0.f);
    NS::AddText(g_newWorldPanel, L"World name (leave empty for Coop):", 13, kDim, NS::kJustLeft, 0.f);

    void* nameRow = NS::Spawn(L"HorizontalBox", g_newWorldPanel);
    if (!nameRow) return false;
    if (void* s = NS::AddVFill(g_newWorldPanel, nameRow, 0.f, NS::kFill, NS::kTop))
        NS::SetSlotPadding(s, P::off::UVerticalBoxSlot_Padding, 0.f, 3.f, 0.f, 6.f);
    g_newNameField = TF::Create(nameRow, L"Coop", 32, 420.f);
    if (!g_newNameField) return false;

    NS::AddText(g_newWorldPanel, L"Game mode:", 13, kDim, NS::kJustLeft, 0.f);
    g_modesGrid = NS::Spawn(L"VerticalBox", g_newWorldPanel);
    if (!g_modesGrid) { ReleaseFields(); return false; }
    if (void* s = NS::AddVFill(g_newWorldPanel, g_modesGrid, 0.f, NS::kFill, NS::kTop))
        NS::SetSlotPadding(s, P::off::UVerticalBoxSlot_Padding, 0.f, 4.f, 0.f, 8.f);

    // Build mode pills BEFORE attaching g_root to switcher so Slate bakes Fill weights properly!
    g_modePills.clear();
    std::vector<size_t> visibleIndices;
    for (int m : kHostableModeOrder) {
        const wchar_t* label = ue_wrap::game_mode::Name(m);
        if (!label || !label[0]) continue;
        ModePill p;
        p.ordinal = m;
        p.label   = label;
        QueryModeAvailability(switcher, m, p.visible, p.unlocked);
        if (!p.visible) {
            g_modePills.push_back(std::move(p));
            continue;
        }
        p.box = NS::Spawn(L"SizeBox", g_modesGrid);
        if (!p.box) { ReleaseFields(); return false; }
        U::SetSizeBoxHeight(p.box, 34.f);
        E::SetWidgetVisibility(p.box, 0);
        void* ovl = NS::AddFramedBox(p.box, kRowBg, kBorderPx);
        p.text = ovl ? NS::AddText(ovl, label, 14, kText, NS::kJustCenter, 0.f) : nullptr;
        if (!ovl || !p.text) { ReleaseFields(); return false; }
        U::SetClipping(p.text, 1);
        if (void* ts = NS::SlotOf(p.text))
            U::SetSlotAlign(ts, P::off::UOverlaySlot_HAlign, P::off::UOverlaySlot_VAlign, NS::kCenter, NS::kCenter);
        U::SetContent(p.box, ovl);
        NS::FramedParts fp{};
        if (!NS::FramedBoxParts(ovl, fp)) { ReleaseFields(); return false; }
        p.edge = fp.edge;
        p.face = fp.face;
        visibleIndices.push_back(g_modePills.size());
        g_modePills.push_back(std::move(p));
    }

    const int modeCols = (visibleIndices.size() <= 4) ? 2 : 3;
    for (size_t idx = 0; idx < visibleIndices.size(); idx += static_cast<size_t>(modeCols)) {
        void* row = NS::Spawn(L"HorizontalBox", g_modesGrid);
        if (!row) { ReleaseFields(); return false; }
        const bool hasNext = (idx + static_cast<size_t>(modeCols)) < visibleIndices.size();
        if (void* rs = NS::AddVFill(g_modesGrid, row, 0.f, NS::kFill, NS::kTop))
            NS::SetSlotPadding(rs, P::off::UVerticalBoxSlot_Padding, 0.f, 0.f, 0.f, hasNext ? 4.f : 0.f);

        for (int colIdx = 0; colIdx < modeCols; ++colIdx) {
            const size_t pos = idx + static_cast<size_t>(colIdx);
            const float rightGap = (colIdx + 1 < modeCols) ? 4.f : 0.f;
            if (pos >= visibleIndices.size()) {
                void* spacer = NS::Spawn(L"SizeBox", row);
                if (spacer) {
                    E::SetWidgetVisibility(spacer, 3);
                    if (void* ms = NS::AddHFill(row, spacer, 1.f, NS::kFill, NS::kCenter))
                        NS::SetSlotPadding(ms, P::off::UHorizontalBoxSlot_Padding, 0.f, 0.f, rightGap, 0.f);
                }
                continue;
            }
            ModePill& p = g_modePills[visibleIndices[pos]];
            if (void* ms = NS::AddHFill(row, p.box, 1.f, NS::kFill, NS::kCenter))
                NS::SetSlotPadding(ms, P::off::UHorizontalBoxSlot_Padding, 0.f, 0.f, rightGap, 0.f);
        }
    }

    // Mode preview card (New World)
    void* modeCard = NS::AddFramedBox(g_newWorldPanel, kBlack, kBorderPx);
    void* modeCol  = modeCard ? NS::Spawn(L"VerticalBox", modeCard) : nullptr;
    if (!modeCard || !modeCol) { ReleaseFields(); return false; }
    if (void* s = U::AddChild(modeCard, modeCol)) {
        U::SetSlotAlign(s, P::off::UOverlaySlot_HAlign, P::off::UOverlaySlot_VAlign, NS::kFill, NS::kTop);
        NS::SetSlotPadding(s, P::off::UOverlaySlot_Padding, 8.f, 6.f, 8.f, 6.f);
    }
    NS::AddVFill(g_newWorldPanel, modeCard, 1.f, NS::kFill, NS::kFill);
    g_modePreviewTitle = NS::AddText(modeCol, L"", 14, kAmber, NS::kJustLeft, 0.f);
    g_modePreviewDesc  = NS::AddText(modeCol, L"", 13, kDim,   NS::kJustLeft, 0.f);
    if (g_modePreviewDesc) U::SetAutoWrapText(g_modePreviewDesc, true);

    // Sub-panel B: Existing Save Info + 1:1 Preview Photo + Backups (Overview tab)
    g_saveInfoPanel = NS::Spawn(L"VerticalBox", detailCol);
    if (!g_saveInfoPanel) { ReleaseFields(); return false; }
    NS::AddVFill(detailCol, g_saveInfoPanel, 1.f, NS::kFill, NS::kFill);

    void* infoTopRow = NS::Spawn(L"HorizontalBox", g_saveInfoPanel);
    if (!infoTopRow) { ReleaseFields(); return false; }
    if (void* s = NS::AddVFill(g_saveInfoPanel, infoTopRow, 0.f, NS::kFill, NS::kTop))
        NS::SetSlotPadding(s, P::off::UVerticalBoxSlot_Padding, 0.f, 0.f, 0.f, 4.f);

    void* previewBox = NS::Spawn(L"SizeBox", infoTopRow);
    void* previewOvl = previewBox ? NS::AddFramedBox(previewBox, kBlack, kBorderPx) : nullptr;
    if (!previewBox || !previewOvl) { ReleaseFields(); return false; }
    U::SetSizeBoxWidth(previewBox, kPreviewSide);
    U::SetSizeBoxHeight(previewBox, kPreviewSide);
    g_previewImg = NS::Spawn(L"Image", previewOvl);
    g_previewEmpty = NS::AddText(previewOvl, L"No preview", 13, kDim, NS::kJustCenter, 0.f);
    if (!g_previewImg) { ReleaseFields(); return false; }
    E::SetWidgetVisibility(g_previewImg, 1);
    if (void* s = U::AddChild(previewOvl, g_previewImg)) {
        U::SetSlotAlign(s, P::off::UOverlaySlot_HAlign, P::off::UOverlaySlot_VAlign, NS::kFill, NS::kFill);
        NS::SetSlotPadding(s, P::off::UOverlaySlot_Padding, kBorderPx, kBorderPx, kBorderPx, kBorderPx);
    }
    if (g_previewEmpty) {
        if (void* ts = NS::SlotOf(g_previewEmpty))
            U::SetSlotAlign(ts, P::off::UOverlaySlot_HAlign, P::off::UOverlaySlot_VAlign, NS::kCenter, NS::kCenter);
    }
    U::SetContent(previewBox, previewOvl);
    if (void* s = NS::AddHFill(infoTopRow, previewBox, 0.f, NS::kLeft, NS::kTop))
        NS::SetSlotPadding(s, P::off::UHorizontalBoxSlot_Padding, 0.f, 0.f, 10.f, 0.f);

    void* metaCol = NS::Spawn(L"VerticalBox", infoTopRow);
    if (!metaCol) { ReleaseFields(); return false; }
    NS::AddHFill(infoTopRow, metaCol, 1.f, NS::kFill, NS::kTop);
    NS::AddText(metaCol, L"SAVE DETAILS", 14, kAccent, NS::kJustLeft, 0.f);
    g_infoTitle   = NS::AddText(metaCol, L"", 16, kText, NS::kJustLeft, 0.f);
    g_infoMeta    = NS::AddText(metaCol, L"", 13, kDim,  NS::kJustLeft, 0.f);
    g_infoVersion = NS::AddText(metaCol, L"", 13, kDim,  NS::kJustLeft, 0.f);
    if (g_infoTitle)   U::SetClipping(g_infoTitle, 1);
    if (g_infoMeta)    U::SetAutoWrapText(g_infoMeta, true);
    if (g_infoVersion) U::SetAutoWrapText(g_infoVersion, true);

    g_backupHeading = NS::AddText(g_saveInfoPanel, L"BACKUPS", 14, kAccent, NS::kJustLeft, 0.f);
    if (void* hs = NS::SlotOf(g_backupHeading))
        NS::SetSlotPadding(hs, P::off::UVerticalBoxSlot_Padding, 0.f, 6.f, 0.f, 3.f);

    void* bkBox = NS::Spawn(L"SizeBox", g_saveInfoPanel);
    void* bkOvl = bkBox ? NS::AddFramedBox(bkBox, kBlack, kBorderPx) : nullptr;
    g_backupList = bkOvl ? NS::Spawn(L"ScrollBox", bkOvl) : nullptr;
    if (!bkBox || !bkOvl || !g_backupList) { ReleaseFields(); return false; }
    U::SetSizeBoxHeight(bkBox, kBackupListH);
    NS::StyleScrollBox(g_backupList);
    if (void* s = U::AddChild(bkOvl, g_backupList)) {
        U::SetSlotAlign(s, P::off::UOverlaySlot_HAlign, P::off::UOverlaySlot_VAlign, NS::kFill, NS::kFill);
        NS::SetSlotPadding(s, P::off::UOverlaySlot_Padding,
                           NS::kNativeRingPx, NS::kNativeRingPx, NS::kNativeRingPx, NS::kNativeRingPx);
    }
    U::SetContent(bkBox, bkOvl);
    NS::AddVFill(g_saveInfoPanel, bkBox, 1.f, NS::kFill, NS::kFill);
    E::SetWidgetVisibility(g_saveInfoPanel, 1);

    // Sub-panel C: World settings editor (World settings tab)
    g_rulesPanel = NS::Spawn(L"VerticalBox", detailCol);
    if (!g_rulesPanel) { ReleaseFields(); return false; }
    NS::AddVFill(detailCol, g_rulesPanel, 1.f, NS::kFill, NS::kFill);

    void* rulesHdr = NS::Spawn(L"HorizontalBox", g_rulesPanel);
    if (!rulesHdr) { ReleaseFields(); return false; }
    if (void* s = NS::AddVFill(g_rulesPanel, rulesHdr, 0.f, NS::kFill, NS::kTop))
        NS::SetSlotPadding(s, P::off::UVerticalBoxSlot_Padding, 0.f, 0.f, 0.f, 4.f);
    g_rulesHeading = NS::AddText(rulesHdr, L"WORLD SETTINGS", 15, kAccent, NS::kJustLeft, 1.f);
    g_rulesResetBtn = BuildCenteredPill(rulesHdr, 26.f, L"Reset defaults", 13);
    if (!g_rulesResetBtn.box) { ReleaseFields(); return false; }
    U::SetSizeBoxWidth(g_rulesResetBtn.box, 130.f);
    U::AddChild(rulesHdr, g_rulesResetBtn.box);
    NS::SetHSlot(NS::SlotOf(g_rulesResetBtn.box), 0.f, NS::kRight, NS::kCenter);

    void* rulesBox = NS::Spawn(L"SizeBox", g_rulesPanel);
    void* rulesOvl = rulesBox ? NS::AddFramedBox(rulesBox, kBlack, kBorderPx) : nullptr;
    g_rulesScroll = rulesOvl ? NS::Spawn(L"ScrollBox", rulesOvl) : nullptr;
    if (!rulesBox || !rulesOvl || !g_rulesScroll) { ReleaseFields(); return false; }
    U::SetSizeBoxHeight(rulesBox, kRulesListH);
    NS::StyleScrollBox(g_rulesScroll);
    if (void* s = U::AddChild(rulesOvl, g_rulesScroll)) {
        U::SetSlotAlign(s, P::off::UOverlaySlot_HAlign, P::off::UOverlaySlot_VAlign, NS::kFill, NS::kFill);
        NS::SetSlotPadding(s, P::off::UOverlaySlot_Padding,
                           NS::kNativeRingPx, NS::kNativeRingPx, NS::kNativeRingPx, NS::kNativeRingPx);
    }
    U::SetContent(rulesBox, rulesOvl);
    NS::AddVFill(g_rulesPanel, rulesBox, 1.f, NS::kFill, NS::kFill);
    E::SetWidgetVisibility(g_rulesPanel, 1);

    // Bottom right: Stacked 2-line Connection cards
    void* connFrame = NS::AddFramedBox(rightCol, kPanel, kBorderPx);
    void* connCol   = connFrame ? NS::Spawn(L"VerticalBox", connFrame) : nullptr;
    if (!connFrame || !connCol) { ReleaseFields(); return false; }
    if (void* s = U::AddChild(connFrame, connCol)) {
        U::SetSlotAlign(s, P::off::UOverlaySlot_HAlign, P::off::UOverlaySlot_VAlign, NS::kFill, NS::kTop);
        NS::SetSlotPadding(s, P::off::UOverlaySlot_Padding, 10.f, 8.f, 10.f, 8.f);
    }
    NS::AddVFill(rightCol, connFrame, 0.f, NS::kFill, NS::kBottom);
    NS::AddText(connCol, L"CONNECTION", 16, kAccent, NS::kJustLeft, 0.f);
    for (int i = 0; i < kConnCount; ++i) {
        g_connRows[i] = BuildStackedCard(connCol, kConnRowH, i == 0 ? 4.f : 0.f);
        if (!g_connRows[i].box) { ReleaseFields(); return false; }
        SetText(g_connRows[i].a, kConnModes[i].title,  kText);
        SetText(g_connRows[i].b, kConnModes[i].detail, kDim);
    }

    // ---- Footer ----
    if (void* footRow = NS::Spawn(L"HorizontalBox", col)) {
        g_backBtn = NS::BuildButton(footRow, backDonor, L"Back", NS::kBtnFontPx);
        g_status  = NS::AddText(footRow, L"", 15, kText, NS::kJustCenter, 1.f);
        g_hostBtn = NS::BuildButton(footRow, backDonor, L"Next", NS::kBtnFontPx);
        if (!g_backBtn || !g_hostBtn) { ReleaseFields(); return false; }
        NS::SetHSlot(NS::SlotOf(g_backBtn), 0.f, NS::kLeft,  NS::kCenter);
        NS::SetHSlot(NS::SlotOf(g_hostBtn), 0.f, NS::kRight, NS::kCenter);
        if (void* s = NS::AddVFill(col, footRow, 0.f, NS::kFill, NS::kBottom))
            NS::SetSlotPadding(s, P::off::UVerticalBoxSlot_Padding, 0.f, kPadPx, 0.f, 0.f);
    }

    g_root = shell.root;
    void* slot = U::AddChild(g_switcher, g_root);
    g_ourIndex = U::IndexOfChild(g_switcher, g_root);
    if (g_ourIndex < 0) {
        UE_LOGE("host_window_native: AddChild failed (slot=%p)", slot);
        ReleaseFields();
        g_root = nullptr;
        return false;
    }
    RefreshModeAvailability(switcher);
    SyncModePreviewCard();
    UE_LOGI("host_window_native: screen built (root=%p list=%p)", g_root, g_list);
    return true;
}

void SyncSaves() {
    const uint64_t rev = sb::CopySaves(g_saves);
    if (rev == g_savesRev && !g_saveRows.empty()) return;
    g_savesRev = rev;

    const int want = static_cast<int>(g_saves.size()) > kMaxSaveRows
                         ? kMaxSaveRows : static_cast<int>(g_saves.size());
    g_visibleSaves = want;
    while (static_cast<int>(g_saveRows.size()) < want) {
        g_saveRows.push_back(BuildFramedRow(g_list, kRowH, 0.44f, 0.34f, 0.22f,
                                            17, 14, NS::kJustRight, NS::kListGapPx));
    }

    for (int i = 0; i < static_cast<int>(g_saveRows.size()); ++i) {
        const bool live = i < want;
        E::SetWidgetVisibility(g_saveRows[static_cast<size_t>(i)].box, live ? 0 : 1);
        if (!live) continue;
        const sb::SaveInfo& s = g_saves[static_cast<size_t>(i)];
        const FramedRow& row = g_saveRows[static_cast<size_t>(i)];

        SetText(row.a, s.displayName.empty() ? s.slot : s.displayName, kText);
        std::wstring mid = s.modeLabel;
        if (!s.backups.empty()) {
            mid += L"  (+" + std::to_wstring(s.backups.size()) + L" bkp)";
        }
        SetText(row.b, mid, kDim);

        const std::wstring day = L"day " + std::to_wstring(s.day);
        if (s.versionConflict)
            SetText(row.c, day + L"  " + (s.version.empty() ? L"unk!" : s.version), kBad);
        else
            SetText(row.c, day, kDim);
    }

    SyncRightPanelDetails();
    RepaintAll();
}

void UpdateHover() {
    const bool showRules  = (g_detailTab == 1);
    const bool movedSaves = g_hover.Poll(g_list, g_visibleSaves);
    const bool movedBkp   = (!showRules && SlotIndex() >= 0)
                                ? g_backupHover.Poll(g_backupList, g_visibleBackups) : false;
    const bool movedRules = showRules
                                ? g_rulesHover.Poll(g_rulesScroll, g_visibleRules) : false;

    static long sLastX = -1, sLastY = -1;
    POINT c{};
    bool ptrMoved = false;
    if (::GetCursorPos(&c)) {
        ptrMoved = (c.x != sLastX || c.y != sLastY);
        sLastX = c.x; sLastY = c.y;
    }
    if (!movedSaves && !movedBkp && !movedRules && !ptrMoved) return;

    const int  prevRow   = g_hoverRow;
    const int  prevBkp   = g_hoverBackup;
    const int  prevRule  = g_hoverRule;
    const int  prevConn  = g_hoverConn;
    const int  prevMode  = g_hoverMode;
    const int  prevTab   = g_hoverTab;
    const bool prevReset = g_hoverRulesReset;

    g_hoverRow        = -2;
    g_hoverBackup     = -1;
    g_hoverRule       = -1;
    g_hoverConn       = -1;
    g_hoverMode       = -1;
    g_hoverTab        = -1;
    g_hoverRulesReset = false;

    long hx = 0, hy = 0;
    if (NS::CursorInWidgetSpace(hx, hy)) {
        for (int i = 0; i < kTabCount; ++i) {
            if (g_tabBtns[i].box && NS::WidgetContains(g_tabBtns[i].box, hx, hy)) {
                g_hoverTab = i;
                break;
            }
        }

        if (g_newGameRow.box && NS::WidgetContains(g_newGameRow.box, hx, hy)) g_hoverRow = -1;
        if (g_hoverRow == -2 && g_hover.Index() >= 0) g_hoverRow = g_hover.Index();

        if (showRules) {
            if (g_rulesResetBtn.box && NS::WidgetContains(g_rulesResetBtn.box, hx, hy))
                g_hoverRulesReset = true;
            else if (g_rulesHover.Index() >= 0)
                g_hoverRule = g_rulesHover.Index();
        } else if (SlotIndex() >= 0) {
            if (g_backupHover.Index() >= 0) g_hoverBackup = g_backupHover.Index();
        } else {
            for (size_t i = 0; i < g_modePills.size(); ++i) {
                const ModePill& p = g_modePills[i];
                if (p.visible && p.unlocked && p.box && NS::WidgetContains(p.box, hx, hy)) {
                    g_hoverMode = static_cast<int>(i);
                    break;
                }
            }
        }

        for (int i = 0; i < kConnCount; ++i) {
            if (g_connRows[i].box && NS::WidgetContains(g_connRows[i].box, hx, hy)) {
                g_hoverConn = i;
                break;
            }
        }
    }

    if (g_hoverRow != prevRow || g_hoverBackup != prevBkp || g_hoverRule != prevRule ||
        g_hoverConn != prevConn || g_hoverMode != prevMode || g_hoverTab != prevTab ||
        g_hoverRulesReset != prevReset) {
        RepaintAll();
    }
}

void DoNext() {
    sm::SaveChoice c;
    const int sel = SlotIndex();
    if (sel < 0) {
        std::string typed = TF::Text(g_newNameField);
        while (!typed.empty() && (typed.back() == ' ' || typed.back() == '\t')) typed.pop_back();
        const size_t firstNon = typed.find_first_not_of(" \t");
        if (firstNon != std::string::npos) typed.erase(0, firstNon);
        else typed.clear();

        c.newGame       = true;
        c.newName       = typed.empty() ? "Coop" : typed;
        c.nameIsDerived = typed.empty();
        c.mode          = static_cast<uint8_t>(g_newMode);

        if (g_newRulesLoaded && !g_newWorldRules.empty()) {
            std::vector<gr::RuleField> defaults;
            gr::ReadDefaultSavedRules(defaults);
            for (size_t i = 0; i < g_newWorldRules.size(); ++i) {
                const gr::RuleField& rf = g_newWorldRules[i];
                bool changed = (i >= defaults.size()) || (defaults[i].key != rf.key);
                if (!changed) {
                    if (rf.kind == gr::Kind::Bool) changed = (rf.bval != defaults[i].bval);
                    else if (rf.kind == gr::Kind::Enum) changed = (rf.ival != defaults[i].ival);
                    else changed = std::fabs(rf.fval - defaults[i].fval) > 0.001f;
                }
                if (changed) c.gameRules.emplace_back(rf.key, gr::SerializeRuleValue(rf));
            }
        }
    } else {
        const sb::SaveInfo& parent = g_saves[static_cast<size_t>(sel)];
        const sb::SaveInfo* target = ActiveTargetSave(parent);
        if (target->versionConflict && g_conflictWarnedSlot != target->slot) {
            g_conflictWarnedSlot = target->slot;
            g_conflictLine = "Conflict version! " +
                             (target->version.empty() ? std::string("unknown") : Narrow(target->version)) +
                             ", game " + Narrow(sb::GameVersion()) + ". Next again to launch.";
            return;
        }
        c.newGame = false;
        c.slot    = Narrow(target->slot);

        if (g_saveRulesDirty && g_saveRulesSlot == target->slot) {
            for (const gr::RuleField& rf : g_saveRules) {
                c.gameRules.emplace_back(rf.key, gr::SerializeRuleValue(rf));
            }
        }
    }

    DropConflictWarning();
    const std::string name = sm::Nickname().empty() ? "Multivoid game"
                                                    : sm::Nickname() + "'s game";
    UE_LOGI("host_window_native: NEXT -- world=%s mode=%u conn=%d rules=%zu name='%s'",
            c.newGame ? c.newName.c_str() : c.slot.c_str(),
            static_cast<unsigned>(c.mode), g_connMode, c.gameRules.size(), name.c_str());
    ui::host_session_settings::Open(c, name, g_connMode);
}

void Show();
void Hide(const char* why);

void HandleRuleClick(int displayIdx, long hx) {
    if (displayIdx < 0 || displayIdx >= static_cast<int>(g_ruleDisplay.size())) return;
    const RuleDisplayItem& item = g_ruleDisplay[static_cast<size_t>(displayIdx)];

    if (item.isHeader) {
        const int c = static_cast<int>(item.cat);
        g_catExpanded[c] = !g_catExpanded[c];
        g_hoverRule = -1;
        g_rulesHover.Reset();
        SyncRulesListUi();
        RepaintAll();
        return;
    }

    if (item.lockedProg || item.lockedDep) return;

    EnsureActiveRulesLoaded();
    std::vector<gr::RuleField>& rules = ActiveRuleVector();
    if (item.ruleIndex < 0 || item.ruleIndex >= static_cast<int>(rules.size())) return;
    gr::RuleField& rf = rules[static_cast<size_t>(item.ruleIndex)];

    if (rf.kind == gr::Kind::Bool) {
        rf.bval = !rf.bval;
    } else if (rf.kind == gr::Kind::Enum) {
        const std::vector<gr::EnumChoice> choices = gr::EnumChoicesForRule(rf.key);
        if (!choices.empty()) {
            size_t next = 0;
            for (size_t i = 0; i < choices.size(); ++i) {
                if (choices[i].value == rf.ival) {
                    next = (i + 1) % choices.size();
                    break;
                }
            }
            rf.ival = choices[next].value;
            rf.valueName = choices[next].name;
        } else {
            rf.ival = (rf.ival + 1) % 4;
            rf.valueName.clear();
        }
    } else {
        bool dec = false;
        if (displayIdx < static_cast<int>(g_ruleRows.size()) && g_ruleRows[static_cast<size_t>(displayIdx)].box) {
            ue_wrap::FVector2D tl{}, sz{};
            if (U::WidgetScreenRect(g_ruleRows[static_cast<size_t>(displayIdx)].box, tl, sz) && sz.X > 1.f) {
                const float relX = (static_cast<float>(hx) - tl.X) / sz.X;
                dec = (relX >= 0.62f && relX < 0.84f);
            }
        }
        float v = rf.fval + (dec ? -0.1f : 0.1f);
        v = std::round(v * 10.f) / 10.f;
        if (v < 0.5f) v = 0.5f;
        if (v > 2.0f) v = 2.0f;
        rf.fval = v;
    }

    if (SlotIndex() >= 0) g_saveRulesDirty = true;
    SyncRulesListUi();
    RepaintAll();
}

void PollChrome() {
    if (!ui::input_focus::IsOurWindowForeground()) return;

    const bool esc = (::GetAsyncKeyState(VK_ESCAPE) & 0x8000) != 0;
    if (!g_escPrimed) { g_escPrimed = !esc; g_prevEsc = esc; }
    else if (g_prevEsc && !esc) {
        g_prevEsc = esc;
        if (TF::ConsumeEscape(g_newNameField)) return;
        Hide("ESC");
        return;
    } else {
        g_prevEsc = esc;
    }

    if (SlotIndex() < 0 && g_detailTab == 0 && TF::ConsumeSubmit(g_newNameField)) {
        DoNext();
        return;
    }

    const bool lmb = (::GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
    if (!g_lmbPrimed) { g_lmbPrimed = !lmb; g_prevLmb = lmb; return; }
    const bool released = g_prevLmb && !lmb;
    g_prevLmb = lmb;
    if (!released) return;

    if (g_backBtn && E::WidgetIsHovered(g_backBtn)) { Hide("BACK"); return; }
    if (g_hostBtn && E::WidgetIsHovered(g_hostBtn)) { DoNext(); return; }

    long hx = 0, hy = 0;
    if (!NS::CursorInWidgetSpace(hx, hy)) return;

    for (int i = 0; i < kTabCount; ++i) {
        if (g_tabBtns[i].box && NS::WidgetContains(g_tabBtns[i].box, hx, hy)) {
            if (g_detailTab != i) {
                g_detailTab = i;
                g_hoverRule = -1;
                g_hoverBackup = -1;
                g_rulesHover.Reset();
                g_backupHover.Reset();
                SyncRightPanelDetails();
                RepaintAll();
            }
            return;
        }
    }

    for (int i = 0; i < kConnCount; ++i) {
        if (g_connRows[i].box && NS::WidgetContains(g_connRows[i].box, hx, hy)) {
            g_connMode = i;
            RepaintAll();
            return;
        }
    }

    if (g_newGameRow.box && NS::WidgetContains(g_newGameRow.box, hx, hy)) {
        g_selectedSlot.clear();
        g_selectedBackupSlot.clear();
        g_saveRulesSlot.clear();
        g_saveRulesDirty = false;
        DropConflictWarning();
        SyncRightPanelDetails();
        RepaintAll();
        return;
    }

    if (g_hoverRow >= 0 && g_hoverRow < static_cast<int>(g_saves.size())) {
        const std::wstring clickedSlot = g_saves[static_cast<size_t>(g_hoverRow)].slot;
        if (clickedSlot != g_selectedSlot) {
            g_selectedSlot = clickedSlot;
            g_selectedBackupSlot.clear();
            g_saveRulesSlot.clear();
            g_saveRulesDirty = false;
            g_backupHover.Reset();
            g_hoverBackup = -1;
            DropConflictWarning();
            SyncRightPanelDetails();
            RepaintAll();
        }
        return;
    }

    if (g_detailTab == 1) {
        if (g_rulesResetBtn.box && NS::WidgetContains(g_rulesResetBtn.box, hx, hy)) {
            gr::ReadDefaultSavedRules(ActiveRuleVector());
            if (SlotIndex() < 0) g_newRulesLoaded = true;
            else                 g_saveRulesDirty = true;
            SyncRulesListUi();
            RepaintAll();
            return;
        }
        if (g_hoverRule >= 0 && g_hoverRule < g_visibleRules) {
            HandleRuleClick(g_hoverRule, hx);
            return;
        }
        return;
    }

    const int selIdx = SlotIndex();
    if (selIdx < 0) {
        for (const ModePill& p : g_modePills) {
            if (p.visible && p.unlocked && p.box && NS::WidgetContains(p.box, hx, hy)) {
                g_newMode = p.ordinal;
                SyncModePreviewCard();
                RepaintAll();
                return;
            }
        }
    } else if (g_hoverBackup >= 0 && g_hoverBackup < g_visibleBackups) {
        const sb::SaveInfo& parent = g_saves[static_cast<size_t>(selIdx)];
        if (g_hoverBackup == 0) {
            g_selectedBackupSlot.clear();
        } else {
            const size_t bIdx = static_cast<size_t>(g_hoverBackup - 1);
            if (bIdx < parent.backups.size())
                g_selectedBackupSlot = parent.backups[bIdx].slot;
        }
        g_saveRulesSlot.clear();
        g_saveRulesDirty = false;
        DropConflictWarning();
        SyncRightPanelDetails();
        RepaintAll();
        return;
    }
}

void BecameLive() {
    g_hover.Reset();
    g_backupHover.Reset();
    g_rulesHover.Reset();
    g_hoverRow        = -2;
    g_hoverBackup     = -1;
    g_hoverRule       = -1;
    g_hoverConn       = -1;
    g_hoverMode       = -1;
    g_hoverTab        = -1;
    g_hoverRulesReset = false;
    g_escPrimed       = false;
    g_lmbPrimed       = false;
}

void Show() {
    if (!g_switcher || !g_root || g_shown) return;
    g_priorIndex = NS::SafePriorIndex(U::SwitcherIndex(g_switcher), g_ourIndex, g_priorIndex);
    U::SwitcherSetIndex(g_switcher, g_ourIndex);
    g_shown = true;
    BecameLive();
    RefreshModeAvailability(g_switcher);
    sb::RefreshAsync();
    SyncSaves();
    DropConflictWarning();
    g_fit.Rearm();
    UE_LOGI("host_window_native: shown (index %d -> %d)", g_priorIndex, g_ourIndex);
}

void Hide(const char* why) {
    if (!g_shown) return;
    g_shown = false;
    TF::Blur(g_newNameField);
    const int32_t now = U::SwitcherIndex(g_switcher);
    if (now == g_ourIndex && g_priorIndex >= 0) U::SwitcherSetIndex(g_switcher, g_priorIndex);
    UE_LOGI("host_window_native: hidden (%s; index was %d, ours %d)", why, now, g_ourIndex);
}

bool Armed() {
    static const bool s = coop::config::ResolveFlag(::coop::config_registry::rows::browser_native);
    return s;
}

bool AutoOpenArmed() {
    static const bool s =
        coop::config::ResolveFlag(::coop::config_registry::rows::host_window_autoopen);
    return s && Armed();
}

}  // namespace

void Open()   { g_wantOpenMs.store(::GetTickCount64(), std::memory_order_relaxed); }
void Close()  { g_wantOpenMs.store(0, std::memory_order_relaxed);
                g_wantClose.store(true, std::memory_order_relaxed); }

void CloseNow() {
    if (!ue_wrap::game_thread::IsGameThread()) {
        Close();
        return;
    }
    g_wantOpenMs.store(0, std::memory_order_relaxed);
    g_wantClose.store(false, std::memory_order_relaxed);
    Hide("replaced by a sibling screen");
}

bool IsOpen() { return g_shown; }

void* BackButton() { return g_backBtn; }
void* NextButton() { return g_hostBtn; }
bool  VersionWarningUp() { return !g_conflictLine.empty(); }

int   SelectedSave()   { return SlotIndex(); }
int   SaveRowCount()   { return g_visibleSaves; }
void* SaveListWidget() { return g_list; }

void OnMenuTick(void* menu, void* switcher) {
    if (!Armed() || !menu || !switcher) return;
    g_switcher = switcher;

    if (menu != g_menu) {
        g_menu = menu;
        ReleaseFields();
        g_root = nullptr; g_frame = nullptr; g_list = nullptr; g_backupList = nullptr;
        g_rulesScroll = nullptr; g_modesGrid = nullptr; g_status = nullptr; g_scrimW = nullptr;
        g_backBtn = nullptr; g_hostBtn = nullptr;
        g_newWorldPanel = nullptr; g_saveInfoPanel = nullptr; g_rulesPanel = nullptr;
        g_previewImg = nullptr; g_previewEmpty = nullptr;
        g_modePreviewTitle = nullptr; g_modePreviewDesc = nullptr;
        g_infoTitle = nullptr; g_infoMeta = nullptr; g_infoVersion = nullptr;
        g_backupHeading = nullptr; g_rulesHeading = nullptr;
        g_newGameRow = FramedRow{};
        g_rulesResetBtn = FramedRow{};
        for (int i = 0; i < kTabCount; ++i) g_tabBtns[i] = FramedRow{};
        g_saveRows.clear();
        g_backupRows.clear();
        g_ruleRows.clear();
        g_ruleDisplay.clear();
        g_modePills.clear();
        for (int i = 0; i < kConnCount; ++i) g_connRows[i] = FramedRow{};
        g_ourIndex = -1; g_shown = false; g_buildAttempts = 0; g_savesRev = 0;
        g_visibleSaves = 0; g_visibleBackups = 0; g_visibleRules = 0;
        g_previewLoadedSlot.clear();
        g_saveRulesSlot.clear();
        g_saveRulesDirty = false;
        g_lastStatus.clear();
        g_lastStatusBad = false;
    }

    if (!g_root) {
        if (g_buildAttempts >= 15) {
            static uint64_t sNextTryMs = 0;
            const uint64_t nowTry = ::GetTickCount64();
            if (nowTry < sNextTryMs) return;
            sNextTryMs = nowTry + 1000;
        }
        if (!BuildScreen(switcher)) {
            ++g_buildAttempts;
            return;
        }
        if (AutoOpenArmed()) {
            ui::server_browser_native::CloseNow();
            Open();
        }
    }
    g_menu = menu;

    if (g_wantClose.exchange(false, std::memory_order_relaxed)) Hide("requested");
    const uint64_t want = g_wantOpenMs.load(std::memory_order_relaxed);
    if (want) {
        g_wantOpenMs.store(0, std::memory_order_relaxed);
        if (::GetTickCount64() - want <= kIntentTtlMs) Show();
    }

    const bool indexIsOurs = g_root && g_ourIndex >= 0 && NS::ActiveIndex() == g_ourIndex;
    if (g_shown && !indexIsOurs) {
        TF::Blur(g_newNameField);
        g_shown = false;
        return;
    }
    if (!g_shown) {
        if (!indexIsOurs) return;
        g_shown = true;
        BecameLive();
    }

    SyncSaves();
    if (SlotIndex() < 0 && g_detailTab == 0) TF::Tick(g_newNameField);
    g_fit.Tick(g_frame, g_backBtn,
               g_detailTab == 1 ? "world settings"
                                : (SlotIndex() < 0 ? "new game" : "save details"));
    UpdateHover();
    PollChrome();

    if (g_status) {
        const bool warning = !g_conflictLine.empty();
        std::string cur = warning ? g_conflictLine : sm::HostStatus();
        if (cur != g_lastStatus || warning != g_lastStatusBad) {
            g_lastStatus = cur;
            g_lastStatusBad = warning;
            SetText(g_status, Widen(cur), warning ? kBad : kText);
        }
    }
}

}  // namespace ui::host_window_native