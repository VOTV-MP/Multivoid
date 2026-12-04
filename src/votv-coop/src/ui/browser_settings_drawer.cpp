#include "ui/browser_settings_drawer.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/text/utf8_codec.h"
#include "ui/native_screen.h"
#include "ui/server_browser_panels.h"
#include "ui/server_browser_rows.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/umg_build.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace ui::browser_settings_drawer {
namespace {

namespace E  = ue_wrap::engine;
namespace U  = ue_wrap::umg;
namespace P  = ue_wrap::profile;
namespace NS = ui::native_screen;
namespace cr = coop::config_registry;

using ue_wrap::FLinearColor;

constexpr float    kGearBtnSize = 34.f;
constexpr float    kDrawerW     = 480.f;
constexpr float    kBorderPx    = 2.f;
constexpr float    kTabPillH    = 30.f;
constexpr float    kRowH        = 42.f;
constexpr uint64_t kAnimMs      = 170;

constexpr int kTabCount = 5;
constexpr const wchar_t* kTabNames[kTabCount] = {
    L"UI",
    L"Browser",
    L"Voice",
    L"Game",
    L"Dev",
};

enum class ItemKind : uint8_t { Flag, Int, Float, Enum };

struct SettingItem {
    int                   tab      = 0;
    ItemKind              kind     = ItemKind::Flag;
    const wchar_t*        label    = L"";
    float                 step     = 1.f;
    const cr::FlagRow*    flagRow  = nullptr;
    const cr::IntRow*     intRow   = nullptr;
    const cr::FloatRow*   floatRow = nullptr;
    const cr::EnumRow*    enumRow  = nullptr;

    const cr::Row* RawRow() const {
        switch (kind) {
            case ItemKind::Flag:  return flagRow  ? flagRow->row  : nullptr;
            case ItemKind::Int:   return intRow   ? intRow->row   : nullptr;
            case ItemKind::Float: return floatRow ? floatRow->row : nullptr;
            case ItemKind::Enum:  return enumRow  ? enumRow->row  : nullptr;
        }
        return nullptr;
    }
};

constexpr SettingItem MakeFlag(int tab, const wchar_t* label, const cr::FlagRow& row) {
    SettingItem it{};
    it.tab = tab; it.kind = ItemKind::Flag; it.label = label; it.flagRow = &row;
    return it;
}

constexpr SettingItem MakeInt(int tab, const wchar_t* label, const cr::IntRow& row, float step) {
    SettingItem it{};
    it.tab = tab; it.kind = ItemKind::Int; it.label = label; it.step = step; it.intRow = &row;
    return it;
}

constexpr SettingItem MakeFloat(int tab, const wchar_t* label, const cr::FloatRow& row, float step) {
    SettingItem it{};
    it.tab = tab; it.kind = ItemKind::Float; it.label = label; it.step = step; it.floatRow = &row;
    return it;
}

constexpr SettingItem MakeEnum(int tab, const wchar_t* label, const cr::EnumRow& row) {
    SettingItem it{};
    it.tab = tab; it.kind = ItemKind::Enum; it.label = label; it.enumRow = &row;
    return it;
}

const SettingItem kItems[] = {
    // 0: UI
    MakeFloat(0, L"UI scale",                 cr::rows::ui_scale,             0.05f),
    MakeFlag (0, L"Net stats overlay",        cr::rows::ui_netstats),
    MakeFlag (0, L"Player nameplates",        cr::rows::nameplate),
    MakeFlag (0, L"Chat: peer actions",       cr::rows::ui_chat_peer_actions),
    MakeFlag (0, L"Chat: skin changes",       cr::rows::ui_chat_skin_changes),
    MakeEnum (0, L"Font: menus",              cr::rows::ui_font_menu),
    MakeEnum (0, L"Font: chat",               cr::rows::ui_font_chat),
    MakeEnum (0, L"Font: net stats",          cr::rows::ui_font_net),
    MakeEnum (0, L"Font: nameplates",         cr::rows::ui_font_nameplate),
    MakeEnum (0, L"Font: toasts",             cr::rows::ui_font_toast),
    MakeFlag (0, L"Native browser (restart)", cr::rows::browser_native),

    // 1: Browser
    MakeEnum (1, L"Censor server names",      cr::rows::browser_censor_server_names),

    // 2: Voice
    MakeFlag (2, L"Voice chat (restart)",     cr::rows::voice_enabled),
    MakeEnum (2, L"Transmit mode",            cr::rows::voice_mode),
    MakeFlag (2, L"3D audio through game",    cr::rows::voice_through_game),
    MakeFloat(2, L"Playback volume",          cr::rows::voice_volume,         0.1f),
    MakeFloat(2, L"Mic gain (dB)",            cr::rows::voice_mic_gain_db,    2.0f),
    MakeFloat(2, L"Activation thresh (dB)",   cr::rows::voice_threshold_db,   2.0f),
    MakeFloat(2, L"Voice range (cm)",         cr::rows::voice_distance_cm,    400.f),

    // 3: Game / Host
    MakeEnum (3, L"Topology",                 cr::rows::net_topology),
    MakeInt  (3, L"Direct UDP port",          cr::rows::net_port,             1.f),
    MakeEnum (3, L"Max players",              cr::rows::net_max_players),
    MakeFlag (3, L"Allow other builds",       cr::rows::net_allow_other_builds),
    MakeFlag (3, L"Allow player cheats",      cr::rows::net_allow_player_cheats),
    MakeFlag (3, L"Shared group hunger",      cr::rows::net_hunger_shared),
    MakeFlag (3, L"Allow backrooms",          cr::rows::world_backrooms),
    MakeEnum (3, L"Sleep speedup",            cr::rows::world_sleep_speedup),

    // 4: Dev
    MakeFlag (4, L"Dev master switch",        cr::rows::enabled),
    MakeFlag (4, L"Developer hotkeys",        cr::rows::devkeys),
    MakeFlag (4, L"Freecam toggle",           cr::rows::freecam),
    MakeFlag (4, L"Unlock spawn menu",        cr::rows::spawn_menu_unlock),
    MakeFlag (4, L"Static 2nd player",        cr::rows::static_2nd_player),
    MakeFlag (4, L"Auto-fill food & sleep",   cr::rows::fill_needs),
    MakeFlag (4, L"Object overlay",           cr::rows::object_overlay),
    MakeFlag (4, L"Ragdoll bone overlay",     cr::rows::ragdoll_bone_overlay),
    MakeFlag (4, L"Voice: test tone",         cr::rows::voice_test_tone),
    MakeFlag (4, L"Voice: loopback",          cr::rows::voice_loopback),
    MakeFlag (4, L"Net: auto rate control",   cr::rows::net_ratecontrol),
    MakeInt  (4, L"Net: fake lag (ms)",       cr::rows::net_fakelag_ms,       25.f),
    MakeInt  (4, L"Net: send loss (%)",       cr::rows::net_fakeloss_send_pct, 5.f),
    MakeInt  (4, L"Net: recv loss (%)",       cr::rows::net_fakeloss_recv_pct, 5.f),
    MakeFlag (4, L"Auto-open browser (boot)", cr::rows::browser_autoopen),
    MakeFlag (4, L"Auto-open host (boot)",    cr::rows::host_window_autoopen),
};

struct FramedRow {
    void* box  = nullptr;
    void* edge = nullptr;
    void* face = nullptr;
    void* a    = nullptr;
    void* b    = nullptr;
};

void* g_gearBox  = nullptr;
void* g_gearEdge = nullptr;
void* g_gearFace = nullptr;
void* g_gearImg  = nullptr;
void* g_gearTex  = nullptr;

void* g_dimScrim    = nullptr;
void* g_drawerBox   = nullptr;
void* g_scroll      = nullptr;
void* g_emptyNote   = nullptr;
void* g_descText    = nullptr;
void* g_resetTabBtn = nullptr;
void* g_resetAllBtn = nullptr;
void* g_closeBtn    = nullptr;

FramedRow g_tabs[kTabCount]{};
std::vector<FramedRow> g_rows;
std::vector<int>       g_visibleItemIdx;

int   g_activeTab = 0;
int   g_hoverTab  = -1;
int   g_hoverRow  = -1;
bool  g_hoverGear = false;
bool  g_hoverResetTab = false;
bool  g_hoverResetAll = false;
bool  g_resetAllArmed = false;

bool     g_open       = false;
float    g_animT      = 0.f;
uint64_t g_lastTickMs = 0;

NS::HoverTracker g_listHover;
void WriteBE32(std::vector<uint8_t>& out, uint32_t v) {
    out.push_back(static_cast<uint8_t>((v >> 24) & 0xFFu));
    out.push_back(static_cast<uint8_t>((v >> 16) & 0xFFu));
    out.push_back(static_cast<uint8_t>((v >> 8) & 0xFFu));
    out.push_back(static_cast<uint8_t>(v & 0xFFu));
}

uint32_t Crc32(const uint8_t* data, size_t len) {
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; ++i) {
        crc ^= data[i];
        for (int b = 0; b < 8; ++b) {
            crc = (crc >> 1) ^ ((crc & 1u) ? 0xEDB88320u : 0u);
        }
    }
    return crc ^ 0xFFFFFFFFu;
}

uint32_t Adler32(const uint8_t* data, size_t len) {
    uint32_t s1 = 1u, s2 = 0u;
    for (size_t i = 0; i < len; ++i) {
        s1 = (s1 + data[i]) % 65521u;
        s2 = (s2 + s1) % 65521u;
    }
    return (s2 << 16) | s1;
}

void AppendChunk(std::vector<uint8_t>& png, const char type[4], const std::vector<uint8_t>& payload) {
    WriteBE32(png, static_cast<uint32_t>(payload.size()));
    const size_t typePos = png.size();
    png.insert(png.end(), type, type + 4);
    png.insert(png.end(), payload.begin(), payload.end());
    const uint32_t crc = Crc32(png.data() + typePos, 4 + payload.size());
    WriteBE32(png, crc);
}

bool SampleGear(float px, float py) {
    const float dx = px - 16.f;
    const float dy = py - 16.f;
    const float r  = std::sqrt(dx * dx + dy * dy);
    if (r < 4.2f) return false;
    if (r <= 9.2f) return true;
    if (r > 13.4f) return false;

    const float ang = std::atan2(dy, dx);
    constexpr float kTwoPi = 6.28318530718f;
    const float sector    = kTwoPi / 8.f;
    const float local     = std::fmod(ang + kTwoPi, sector) - sector * 0.5f;
    const float halfTooth = sector * 0.21f * (10.5f / (std::max)(r, 9.2f));
    return std::fabs(local) <= halfTooth;
}

void* CreateGearTexture() {
    constexpr int W = 32, H = 32;
    std::vector<uint8_t> raw;
    raw.reserve(static_cast<size_t>(H) * (1u + W * 4u));

    for (int y = 0; y < H; ++y) {
        raw.push_back(0);
        for (int x = 0; x < W; ++x) {
            int hits = 0;
            for (int sy = 0; sy < 4; ++sy) {
                for (int sx = 0; sx < 4; ++sx) {
                    const float px = static_cast<float>(x) + (static_cast<float>(sx) + 0.5f) * 0.25f;
                    const float py = static_cast<float>(y) + (static_cast<float>(sy) + 0.5f) * 0.25f;
                    if (SampleGear(px, py)) ++hits;
                }
            }
            const uint8_t alpha = static_cast<uint8_t>((hits * 255 + 8) / 16);
            raw.push_back(255);
            raw.push_back(255);
            raw.push_back(255);
            raw.push_back(alpha);
        }
    }

    std::vector<uint8_t> png = {0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A};

    std::vector<uint8_t> ihdr;
    WriteBE32(ihdr, W);
    WriteBE32(ihdr, H);
    ihdr.push_back(8);
    ihdr.push_back(6);
    ihdr.push_back(0);
    ihdr.push_back(0);
    ihdr.push_back(0);
    AppendChunk(png, "IHDR", ihdr);

    std::vector<uint8_t> zlib;
    zlib.push_back(0x78);
    zlib.push_back(0x01);
    zlib.push_back(0x01);
    const uint16_t len  = static_cast<uint16_t>(raw.size());
    const uint16_t nlen = static_cast<uint16_t>(~len);
    zlib.push_back(static_cast<uint8_t>(len & 0xFFu));
    zlib.push_back(static_cast<uint8_t>((len >> 8) & 0xFFu));
    zlib.push_back(static_cast<uint8_t>(nlen & 0xFFu));
    zlib.push_back(static_cast<uint8_t>((nlen >> 8) & 0xFFu));
    zlib.insert(zlib.end(), raw.begin(), raw.end());
    WriteBE32(zlib, Adler32(raw.data(), raw.size()));
    AppendChunk(png, "IDAT", zlib);
    AppendChunk(png, "IEND", {});

    return U::CreateTextureFromImageBytes(png.data(), png.size());
}

std::vector<std::string> SplitEnumTokens(const char* tokens) {
    std::vector<std::string> out;
    if (!tokens) return out;
    const char* cur = tokens;
    while (*cur) {
        const char* bar = std::strchr(cur, '|');
        const size_t len = bar ? static_cast<size_t>(bar - cur) : std::strlen(cur);
        if (len > 0) out.emplace_back(cur, len);
        if (!bar) break;
        cur = bar + 1;
    }
    return out;
}

std::wstring FormatItemValue(const SettingItem& it, bool& outHighlight) {
    outHighlight = false;
    switch (it.kind) {
        case ItemKind::Flag: {
            const bool on = coop::config::ResolveFlag(*it.flagRow);
            outHighlight = on;
            return on ? L"ON" : L"OFF";
        }
        case ItemKind::Int: {
            const long v = coop::config::ResolveInt(*it.intRow);
            outHighlight = true;
            wchar_t buf[48];
            std::swprintf(buf, 48, L"[-]  %ld  [+]", v);
            return buf;
        }
        case ItemKind::Float: {
            const float v = coop::config::ResolveFloat(*it.floatRow);
            outHighlight = true;
            wchar_t buf[48];
            if (it.step < 0.99f) std::swprintf(buf, 48, L"[-]  %.2f  [+]", static_cast<double>(v));
            else                 std::swprintf(buf, 48, L"[-]  %.0f  [+]", static_cast<double>(v));
            return buf;
        }
        case ItemKind::Enum: {
            const std::string v = coop::config::ResolveEnum(*it.enumRow);
            outHighlight = (v != "off");
            return coop::text::FromUtf8Lossy(v.data(), v.size());
        }
    }
    return L"";
}

void ResetSingleItem(const SettingItem& it) {
    switch (it.kind) {
        case ItemKind::Flag:  coop::config::ResetValue(*it.flagRow);  break;
        case ItemKind::Int:   coop::config::ResetValue(*it.intRow);   break;
        case ItemKind::Float: coop::config::ResetValue(*it.floatRow); break;
        case ItemKind::Enum:  coop::config::ResetValue(*it.enumRow);  break;
    }
}

void RefreshBrowserOnCensorChange() {
    ui::server_browser_rows::Sync();
    ui::server_browser_panels::Sync(true);
}

void ResetTabDefaults(int tab) {
    bool touchedCensor = false;
    for (const SettingItem& it : kItems) {
        if (it.tab != tab) continue;
        ResetSingleItem(it);
        if (it.RawRow() == cr::rows::browser_censor_server_names.row)
            touchedCensor = true;
    }
    if (touchedCensor) RefreshBrowserOnCensorChange();
}

void ResetAllDefaults() {
    for (const SettingItem& it : kItems) {
        ResetSingleItem(it);
    }
    RefreshBrowserOnCensorChange();
}

void ApplyItemClick(const SettingItem& it, int rowIdx, long hx) {
    switch (it.kind) {
        case ItemKind::Flag: {
            const bool next = !coop::config::ResolveFlag(*it.flagRow);
            coop::config::SetValue(*it.flagRow, next ? "1" : "0");
            break;
        }
        case ItemKind::Enum: {
            const std::vector<std::string> choices = SplitEnumTokens(it.enumRow->row->tokens);
            if (!choices.empty()) {
                const std::string cur = coop::config::ResolveEnum(*it.enumRow);
                size_t next = 0;
                for (size_t i = 0; i < choices.size(); ++i) {
                    if (_stricmp(choices[i].c_str(), cur.c_str()) == 0) {
                        next = (i + 1) % choices.size();
                        break;
                    }
                }
                coop::config::SetValue(*it.enumRow, choices[next].c_str());
            }
            break;
        }
        case ItemKind::Int: {
            bool dec = false;
            if (rowIdx >= 0 && rowIdx < static_cast<int>(g_rows.size()) && g_rows[static_cast<size_t>(rowIdx)].box) {
                ue_wrap::FVector2D tl{}, sz{};
                if (U::WidgetScreenRect(g_rows[static_cast<size_t>(rowIdx)].box, tl, sz) && sz.X > 1.f) {
                    const float relX = (static_cast<float>(hx) - tl.X) / sz.X;
                    dec = (relX >= 0.60f && relX < 0.80f);
                }
            }
            const long cur  = coop::config::ResolveInt(*it.intRow);
            const long step = static_cast<long>(it.step);
            const long lo   = static_cast<long>(it.intRow->row->lo);
            const long hi   = static_cast<long>(it.intRow->row->hi);
            const long next = std::clamp(cur + (dec ? -step : step), lo, hi);
            char buf[32];
            std::snprintf(buf, sizeof(buf), "%ld", next);
            coop::config::SetValue(*it.intRow, buf);
            break;
        }
        case ItemKind::Float: {
            bool dec = false;
            if (rowIdx >= 0 && rowIdx < static_cast<int>(g_rows.size()) && g_rows[static_cast<size_t>(rowIdx)].box) {
                ue_wrap::FVector2D tl{}, sz{};
                if (U::WidgetScreenRect(g_rows[static_cast<size_t>(rowIdx)].box, tl, sz) && sz.X > 1.f) {
                    const float relX = (static_cast<float>(hx) - tl.X) / sz.X;
                    dec = (relX >= 0.60f && relX < 0.80f);
                }
            }
            const float cur  = coop::config::ResolveFloat(*it.floatRow);
            const float lo   = static_cast<float>(it.floatRow->row->lo);
            const float hi   = static_cast<float>(it.floatRow->row->hi);
            float next = cur + (dec ? -it.step : it.step);
            if (it.step < 0.99f) next = std::round(next * 100.f) / 100.f;
            else                 next = std::round(next);
            next = std::clamp(next, lo, hi);
            char buf[32];
            std::snprintf(buf, sizeof(buf), "%.2f", static_cast<double>(next));
            coop::config::SetValue(*it.floatRow, buf);
            break;
        }
    }

    if (it.RawRow() == cr::rows::browser_censor_server_names.row) {
        RefreshBrowserOnCensorChange();
    }
}

FramedRow BuildTabPill(void* parent, const wchar_t* label) {
    FramedRow r{};
    r.box = NS::Spawn(L"SizeBox", parent);
    if (!r.box) return r;
    U::SetSizeBoxHeight(r.box, kTabPillH);
    E::SetWidgetVisibility(r.box, 0);

    void* ovl = NS::AddFramedBox(r.box, NS::RowBg(), kBorderPx);
    r.a = ovl ? NS::AddText(ovl, label, 13, NS::Text(), NS::kJustCenter, 0.f) : nullptr;
    if (!ovl || !r.a) return FramedRow{};
    U::SetClipping(r.a, 1);
    if (void* ts = NS::SlotOf(r.a))
        U::SetSlotAlign(ts, P::off::UOverlaySlot_HAlign, P::off::UOverlaySlot_VAlign,
                        NS::kCenter, NS::kCenter);

    U::SetContent(r.box, ovl);
    NS::FramedParts fp{};
    if (!NS::FramedBoxParts(ovl, fp)) return FramedRow{};
    r.edge = fp.edge;
    r.face = fp.face;
    return r;
}

FramedRow BuildSettingRow(void* parent) {
    FramedRow r{};
    r.box = NS::Spawn(L"SizeBox", parent);
    if (!r.box) return r;
    U::SetSizeBoxHeight(r.box, kRowH);
    E::SetWidgetVisibility(r.box, 0);

    void* ovl = NS::AddFramedBox(r.box, NS::RowBg(), kBorderPx);
    void* hb  = ovl ? NS::Spawn(L"HorizontalBox", ovl) : nullptr;
    if (!ovl || !hb) return FramedRow{};
    if (void* s = U::AddChild(ovl, hb)) {
        U::SetSlotAlign(s, P::off::UOverlaySlot_HAlign, P::off::UOverlaySlot_VAlign,
                        NS::kFill, NS::kCenter);
        NS::SetSlotPadding(s, P::off::UOverlaySlot_Padding, 10.f, 0.f, 10.f, 0.f);
    }

    r.a = NS::AddText(hb, L"", 14, NS::Text(), NS::kJustLeft, 0.60f);
    r.b = NS::AddText(hb, L"", 14, NS::Amber(), NS::kJustRight, 0.40f);
    if (r.a) U::SetClipping(r.a, 1);
    if (r.b) U::SetClipping(r.b, 1);

    U::SetContent(r.box, ovl);
    NS::FramedParts fp{};
    if (!NS::FramedBoxParts(ovl, fp) || !r.a || !r.b) return FramedRow{};
    r.edge = fp.edge;
    r.face = fp.face;

    if (void* s = U::AddChild(parent, r.box))
        U::SetSlotPaddingLive(s, 0.f, 0.f, 0.f, NS::kListGapPx);
    return r;
}

void PaintGear() {
    if (!g_gearBox) return;
    NS::ApplySelectableSkin(g_gearFace, g_gearEdge, g_hoverGear, g_open);
    if (g_gearImg) {
        const FLinearColor tint = g_hoverGear ? NS::Hover() : (g_open ? NS::Amber() : NS::Accent());
        U::SetImageTint(g_gearImg, tint);
    }
}

void UpdateDescriptionLine() {
    if (!g_descText) return;
    if (g_resetAllArmed) {
        E::SetWidgetText(g_descText, L"Click 'Reset all' again to confirm resetting EVERY tab to defaults.");
        E::SetTextBlockColorDispatch(g_descText, NS::Bad());
        return;
    }
    E::SetTextBlockColorDispatch(g_descText, NS::Dim());
    if (g_hoverResetTab) {
        E::SetWidgetText(g_descText, L"Reset settings in the current tab to their defaults.");
        return;
    }
    if (g_hoverResetAll) {
        E::SetWidgetText(g_descText, L"Reset ALL settings in all tabs to defaults (requires second click).");
        return;
    }
    if (g_hoverRow >= 0 && g_hoverRow < static_cast<int>(g_visibleItemIdx.size())) {
        const SettingItem& it = kItems[g_visibleItemIdx[static_cast<size_t>(g_hoverRow)]];
        if (const cr::Row* r = it.RawRow()) {
            if (r->desc && r->desc[0]) {
                const std::wstring w = coop::text::FromUtf8Lossy(r->desc, std::strlen(r->desc));
                E::SetWidgetText(g_descText, w.c_str());
                return;
            }
        }
    }
    E::SetWidgetText(g_descText, L"Changes save to multivoid.ini and apply live where supported.");
}

void PaintDrawer() {
    for (int i = 0; i < kTabCount; ++i) {
        const bool sel = (i == g_activeTab);
        const bool hov = (i == g_hoverTab);
        NS::ApplySelectableSkin(g_tabs[i].face, g_tabs[i].edge, hov, sel);
        if (g_tabs[i].a) {
            const bool lit = NS::PointerLit(hov, sel);
            E::SetTextBlockColorDispatch(g_tabs[i].a, lit ? NS::Hover() : (sel ? NS::Amber() : NS::Text()));
        }
    }

    for (size_t i = 0; i < g_rows.size(); ++i) {
        if (i >= g_visibleItemIdx.size()) break;
        const SettingItem& it = kItems[g_visibleItemIdx[i]];
        const bool hov = (static_cast<int>(i) == g_hoverRow);
        bool highlight = false;
        const std::wstring val = FormatItemValue(it, highlight);

        NS::ApplySelectableSkin(g_rows[i].face, g_rows[i].edge, hov, false);
        if (g_rows[i].a) E::SetTextBlockColorDispatch(g_rows[i].a, hov ? NS::Hover() : NS::Text());
        if (g_rows[i].b) {
            E::SetWidgetText(g_rows[i].b, val.c_str());
            const FLinearColor col =
                (it.kind == ItemKind::Flag)
                    ? (highlight ? NS::Own() : NS::Dim())
                    : ((it.kind == ItemKind::Enum && !highlight)
                           ? NS::Dim()
                           : (hov ? NS::Hover() : NS::Amber()));
            E::SetTextBlockColorDispatch(g_rows[i].b, col);
        }
    }

    UpdateDescriptionLine();
}

void SyncTabContent() {
    g_visibleItemIdx.clear();
    for (size_t i = 0; i < sizeof(kItems) / sizeof(kItems[0]); ++i) {
        if (kItems[i].tab == g_activeTab)
            g_visibleItemIdx.push_back(static_cast<int>(i));
    }

    while (g_rows.size() < g_visibleItemIdx.size()) {
        FramedRow r = BuildSettingRow(g_scroll);
        if (!r.box) break;
        g_rows.push_back(r);
    }

    for (size_t i = 0; i < g_rows.size(); ++i) {
        const bool live = i < g_visibleItemIdx.size();
        E::SetWidgetVisibility(g_rows[i].box, live ? 0 : 1);
        if (!live) continue;
        const SettingItem& it = kItems[g_visibleItemIdx[i]];
        E::SetWidgetText(g_rows[i].a, it.label);
    }

    if (g_emptyNote)
        E::SetWidgetVisibility(g_emptyNote, g_visibleItemIdx.empty() ? 0 : 1);

    U::SetScrollOffset(g_scroll, 0.f);
    g_hoverRow = -1;
    g_listHover.Reset();
    PaintDrawer();
}

void ApplyAnimationPose() {
    const float t     = std::clamp(g_animT, 0.f, 1.f);
    const float inv   = 1.f - t;
    const float eased = 1.f - inv * inv * inv;

    const bool visible = (t > 0.001f);
    if (g_dimScrim) {
        E::SetWidgetVisibility(g_dimScrim, visible ? 0 : 1);
        U::SetImageTint(g_dimScrim, FLinearColor{0.f, 0.f, 0.f, 0.45f * eased});
    }
    if (g_drawerBox) {
        E::SetWidgetVisibility(g_drawerBox, visible ? 0 : 1);
        U::SetRenderTranslation(g_drawerBox, ue_wrap::FVector2D{kDrawerW * (1.f - eased), 0.f});
    }
}

void SetOpen(bool open, const char* why) {
    if (g_open == open) return;
    g_open = open;
    UE_LOGW("browser_settings_drawer: %s (%s)", g_open ? "OPEN" : "CLOSE", why ? why : "unknown");
    g_resetAllArmed = false;
    g_lastTickMs = ::GetTickCount64();
    if (g_open) {
        g_hoverTab = -1;
        g_hoverRow = -1;
        g_hoverResetTab = false;
        g_hoverResetAll = false;
        SyncTabContent();
        ApplyAnimationPose();
    }
    PaintGear();
}

}  // namespace

bool Build(const NS::WindowShell& shell, void* backDonor) {
    Forget();
    if (!shell.overlay || !shell.titleRow || !backDonor) return false;

    U::SetClipping(shell.overlay, 1);

    g_gearBox = NS::Spawn(L"SizeBox", shell.titleRow);
    if (!g_gearBox) return false;
    U::SetSizeBoxWidth(g_gearBox, kGearBtnSize);
    U::SetSizeBoxHeight(g_gearBox, kGearBtnSize);

    void* gearOvl = NS::AddFramedBox(g_gearBox, NS::RowBg(), kBorderPx);
    g_gearImg     = gearOvl ? NS::Spawn(L"Image", gearOvl) : nullptr;
    if (!gearOvl || !g_gearImg) return false;

    g_gearTex = CreateGearTexture();
    if (g_gearTex) {
        U::SetImageTexture(g_gearImg, g_gearTex, false);
    } else {
        UE_LOGW("browser_settings_drawer: CreateGearTexture returned null");
    }
    if (void* s = U::AddChild(gearOvl, g_gearImg)) {
        U::SetSlotAlign(s, P::off::UOverlaySlot_HAlign, P::off::UOverlaySlot_VAlign,
                        NS::kFill, NS::kFill);
        NS::SetSlotPadding(s, P::off::UOverlaySlot_Padding, 6.f, 6.f, 6.f, 6.f);
    }
    U::SetContent(g_gearBox, gearOvl);

    NS::FramedParts gfp{};
    if (!NS::FramedBoxParts(gearOvl, gfp)) return false;
    g_gearEdge = gfp.edge;
    g_gearFace = gfp.face;

    if (void* s = NS::AddHFill(shell.titleRow, g_gearBox, 0.f, NS::kRight, NS::kCenter))
        NS::SetSlotPadding(s, P::off::UHorizontalBoxSlot_Padding, 6.f, 0.f, 0.f, 0.f);

    g_dimScrim = NS::Spawn(L"Image", shell.overlay);
    if (!g_dimScrim) return false;
    U::SetImageTintRaw(g_dimScrim, FLinearColor{0.f, 0.f, 0.f, 0.f});
    E::SetWidgetVisibility(g_dimScrim, 1);
    if (void* s = U::AddChild(shell.overlay, g_dimScrim)) {
        U::SetSlotAlign(s, P::off::UOverlaySlot_HAlign, P::off::UOverlaySlot_VAlign,
                        NS::kFill, NS::kFill);
        NS::SetSlotPadding(s, P::off::UOverlaySlot_Padding,
                           NS::kNativeRingPx, NS::kNativeRingPx,
                           NS::kNativeRingPx, NS::kNativeRingPx);
    }

    g_drawerBox     = NS::Spawn(L"SizeBox", shell.overlay);
    void* drawerOvl = g_drawerBox ? NS::AddFramedBox(g_drawerBox, NS::Panel(), kBorderPx, true) : nullptr;
    void* col       = drawerOvl ? NS::Spawn(L"VerticalBox", drawerOvl) : nullptr;
    if (!g_drawerBox || !drawerOvl || !col) return false;

    U::SetSizeBoxWidth(g_drawerBox, kDrawerW);
    E::SetWidgetVisibility(g_drawerBox, 1);
    if (void* s = U::AddChild(drawerOvl, col)) {
        U::SetSlotAlign(s, P::off::UOverlaySlot_HAlign, P::off::UOverlaySlot_VAlign,
                        NS::kFill, NS::kFill);
        NS::SetSlotPadding(s, P::off::UOverlaySlot_Padding, 12.f, 10.f, 12.f, 10.f);
    }
    U::SetContent(g_drawerBox, drawerOvl);
    if (void* s = U::AddChild(shell.overlay, g_drawerBox)) {
        U::SetSlotAlign(s, P::off::UOverlaySlot_HAlign, P::off::UOverlaySlot_VAlign,
                        NS::kRight, NS::kFill);
        NS::SetSlotPadding(s, P::off::UOverlaySlot_Padding,
                           0.f, NS::kNativeRingPx, NS::kNativeRingPx, NS::kNativeRingPx);
    }

    if (void* hdr = NS::AddText(col, L"MULTIVOID SETTINGS", 18, NS::Accent(), NS::kJustLeft, 0.f)) {
        if (void* s = NS::SlotOf(hdr))
            NS::SetSlotPadding(s, P::off::UVerticalBoxSlot_Padding, 0.f, 0.f, 0.f, 8.f);
    }

    void* tabRow = NS::Spawn(L"HorizontalBox", col);
    if (!tabRow) return false;
    if (void* s = NS::AddVFill(col, tabRow, 0.f, NS::kFill, NS::kTop))
        NS::SetSlotPadding(s, P::off::UVerticalBoxSlot_Padding, 0.f, 0.f, 0.f, 8.f);
    for (int i = 0; i < kTabCount; ++i) {
        g_tabs[i] = BuildTabPill(tabRow, kTabNames[i]);
        if (!g_tabs[i].box) return false;
        if (void* ts = NS::AddHFill(tabRow, g_tabs[i].box, 1.f, NS::kFill, NS::kCenter))
            NS::SetSlotPadding(ts, P::off::UHorizontalBoxSlot_Padding,
                               0.f, 0.f, (i + 1 < kTabCount) ? 4.f : 0.f, 0.f);
    }

    void* listOvl = NS::AddFramedBox(col, NS::Black(), kBorderPx);
    g_scroll      = listOvl ? NS::Spawn(L"ScrollBox", listOvl) : nullptr;
    g_emptyNote   = listOvl ? NS::AddText(listOvl, L"No settings in this tab yet.", 14,
                                          NS::Dim(), NS::kJustCenter, 0.f) : nullptr;
    if (!listOvl || !g_scroll || !g_emptyNote) return false;
    NS::StyleScrollBox(g_scroll);
    if (void* s = U::AddChild(listOvl, g_scroll)) {
        U::SetSlotAlign(s, P::off::UOverlaySlot_HAlign, P::off::UOverlaySlot_VAlign,
                        NS::kFill, NS::kFill);
        NS::SetSlotPadding(s, P::off::UOverlaySlot_Padding,
                           NS::kNativeRingPx, NS::kNativeRingPx,
                           NS::kNativeRingPx, NS::kNativeRingPx);
    }
    if (void* s = NS::SlotOf(g_emptyNote))
        U::SetSlotAlign(s, P::off::UOverlaySlot_HAlign, P::off::UOverlaySlot_VAlign,
                        NS::kCenter, NS::kCenter);
    E::SetWidgetVisibility(g_emptyNote, 1);

    if (void* s = NS::AddVFill(col, listOvl, 1.f, NS::kFill, NS::kFill))
        NS::SetSlotPadding(s, P::off::UVerticalBoxSlot_Padding, 0.f, 0.f, 0.f, 6.f);

    void* descBox = NS::Spawn(L"SizeBox", col);
    void* descOvl = descBox ? NS::AddFramedBox(descBox, NS::Black(), kBorderPx) : nullptr;
    g_descText    = descOvl ? NS::AddText(descOvl, L"", 12, NS::Dim(), NS::kJustLeft, 0.f) : nullptr;
    if (!descBox || !descOvl || !g_descText) return false;
    U::SetSizeBoxHeight(descBox, 64.f);
    U::SetAutoWrapText(g_descText, true);
    U::SetClipping(g_descText, 1);
    if (void* s = U::AddChild(descOvl, g_descText)) {
        U::SetSlotAlign(s, P::off::UOverlaySlot_HAlign, P::off::UOverlaySlot_VAlign,
                        NS::kFill, NS::kTop);
        NS::SetSlotPadding(s, P::off::UOverlaySlot_Padding, 8.f, 6.f, 8.f, 6.f);
    }
    U::SetContent(descBox, descOvl);
    if (void* s = NS::AddVFill(col, descBox, 0.f, NS::kFill, NS::kBottom))
        NS::SetSlotPadding(s, P::off::UVerticalBoxSlot_Padding, 0.f, 0.f, 0.f, 6.f);

    if (void* foot = NS::Spawn(L"HorizontalBox", col)) {
        g_resetTabBtn = NS::BuildButton(foot, backDonor, L"Reset tab", 16);
        g_resetAllBtn = NS::BuildButton(foot, backDonor, L"Reset all", 16);
        void* gap     = NS::Spawn(L"Spacer", foot);
        if (gap) NS::AddHFill(foot, gap, 1.f, NS::kFill, NS::kFill);
        g_closeBtn    = NS::BuildButton(foot, backDonor, L"Close", NS::kBtnFontPx);
        if (!g_resetTabBtn || !g_resetAllBtn || !g_closeBtn) return false;

        if (void* s = NS::SlotOf(g_resetTabBtn))
            NS::SetSlotPadding(s, P::off::UHorizontalBoxSlot_Padding, 0.f, 0.f, 6.f, 0.f);
        NS::SetHSlot(NS::SlotOf(g_closeBtn), 0.f, NS::kRight, NS::kCenter);
        NS::AddVFill(col, foot, 0.f, NS::kFill, NS::kBottom);
    }

    PaintGear();
    SyncTabContent();
    ApplyAnimationPose();
    return true;
}

void Forget() {
    if (g_open) UE_LOGW("browser_settings_drawer: CLOSE (Forget)");
    g_gearBox = g_gearEdge = g_gearFace = g_gearImg = g_gearTex = nullptr;
    g_dimScrim = g_drawerBox = g_scroll = g_emptyNote = g_descText = nullptr;
    g_resetTabBtn = g_resetAllBtn = g_closeBtn = nullptr;
    for (int i = 0; i < kTabCount; ++i) g_tabs[i] = FramedRow{};
    g_rows.clear();
    g_visibleItemIdx.clear();
    g_open = false;
    g_animT = 0.f;
    g_hoverGear = false;
    g_hoverResetTab = false;
    g_hoverResetAll = false;
    g_resetAllArmed = false;
    g_hoverTab = -1;
    g_hoverRow = -1;
    g_listHover.Reset();
}

void OnBrowserShown() {
    if (g_open) UE_LOGW("browser_settings_drawer: CLOSE (OnBrowserShown)");
    g_open = false;
    g_animT = 0.f;
    g_hoverGear = false;
    g_hoverResetTab = false;
    g_hoverResetAll = false;
    g_resetAllArmed = false;
    g_hoverTab = -1;
    g_hoverRow = -1;
    g_listHover.Reset();
    PaintGear();
    ApplyAnimationPose();
}

bool IsOpen() { return g_open; }

void Close() { SetOpen(false, "Close"); }

void Tick() {
    const uint64_t now = ::GetTickCount64();
    const float dt = (g_lastTickMs > 0 && now > g_lastTickMs)
                         ? static_cast<float>(now - g_lastTickMs) / static_cast<float>(kAnimMs)
                         : 0.f;
    g_lastTickMs = now;

    const float target = g_open ? 1.f : 0.f;
    if (g_animT != target) {
        if (g_open) g_animT = (std::min)(1.f, g_animT + (std::max)(dt, 0.01f));
        else        g_animT = (std::max)(0.f, g_animT - (std::max)(dt, 0.01f));
        ApplyAnimationPose();
    }

    const bool hoverGearNow = NS::CursorOverWidget(g_gearBox);
    if (hoverGearNow != g_hoverGear) {
        g_hoverGear = hoverGearNow;
        PaintGear();
    }

    if (!g_open) return;

    const bool movedList = g_listHover.Poll(g_scroll, static_cast<int32_t>(g_visibleItemIdx.size()));
    int newTab = -1;
    long hx = 0, hy = 0;
    if (NS::CursorInWidgetSpace(hx, hy)) {
        for (int i = 0; i < kTabCount; ++i) {
            if (g_tabs[i].box && NS::WidgetContains(g_tabs[i].box, hx, hy)) {
                newTab = i;
                break;
            }
        }
    }
    const bool newHovResetTab = g_resetTabBtn && E::WidgetIsHovered(g_resetTabBtn);
    const bool newHovResetAll = g_resetAllBtn && E::WidgetIsHovered(g_resetAllBtn);
    const int  newRow         = g_listHover.Index();

    if (movedList || newTab != g_hoverTab || newRow != g_hoverRow ||
        newHovResetTab != g_hoverResetTab || newHovResetAll != g_hoverResetAll) {
        g_hoverTab      = newTab;
        g_hoverRow      = newRow;
        g_hoverResetTab = newHovResetTab;
        g_hoverResetAll = newHovResetAll;
        PaintDrawer();
    }
}

bool OnReleaseEdge() {
    if (g_gearBox && NS::CursorOverWidget(g_gearBox)) {
        SetOpen(!g_open, "gear");
        return true;
    }
    if (!g_open) return false;

    if (g_closeBtn && E::WidgetIsHovered(g_closeBtn)) {
        SetOpen(false, "close_btn");
        return true;
    }
    if (g_resetTabBtn && E::WidgetIsHovered(g_resetTabBtn)) {
        g_resetAllArmed = false;
        ResetTabDefaults(g_activeTab);
        PaintDrawer();
        return true;
    }
    if (g_resetAllBtn && E::WidgetIsHovered(g_resetAllBtn)) {
        if (!g_resetAllArmed) {
            g_resetAllArmed = true;
            UpdateDescriptionLine();
        } else {
            g_resetAllArmed = false;
            ResetAllDefaults();
            PaintDrawer();
        }
        return true;
    }

    g_resetAllArmed = false;

    long hx = 0, hy = 0;
    if (!NS::CursorInWidgetSpace(hx, hy)) {
        UpdateDescriptionLine();
        return true;
    }

    for (int i = 0; i < kTabCount; ++i) {
        if (g_tabs[i].box && NS::WidgetContains(g_tabs[i].box, hx, hy)) {
            if (g_activeTab != i) {
                g_activeTab = i;
                SyncTabContent();
            } else {
                UpdateDescriptionLine();
            }
            return true;
        }
    }

    if (g_hoverRow >= 0 && g_hoverRow < static_cast<int>(g_visibleItemIdx.size())) {
        const SettingItem& it = kItems[g_visibleItemIdx[static_cast<size_t>(g_hoverRow)]];
        ApplyItemClick(it, g_hoverRow, hx);
        PaintDrawer();
        return true;
    }

    ue_wrap::FVector2D drawerTl{}, drawerSz{};
    if (g_drawerBox && U::WidgetScreenRect(g_drawerBox, drawerTl, drawerSz) &&
        drawerSz.X > 1.f && drawerSz.Y > 1.f &&
        !NS::WidgetContains(g_drawerBox, hx, hy)) {
        UE_LOGW("browser_settings_drawer: outside click at (%ld,%ld) -> closing", hx, hy);
        SetOpen(false, "outside_click");
    } else {
        UpdateDescriptionLine();
    }
    return true;
}

}  // namespace ui::browser_settings_drawer