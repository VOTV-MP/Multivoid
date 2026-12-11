// ui/host_window_details.cpp -- see ui/host_window_details.h.

#include "ui/host_window_details.h"

#include "ui/host_window_rows.h"
#include "ui/native_screen.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/gvas_meta.h"
#include "ue_wrap/engine/umg_build.h"

#include <cstdint>
#include <cstdio>
#include <string>
#include <utility>
#include <vector>

namespace ui::host_window_details {
namespace {

namespace E  = ue_wrap::engine;
namespace U  = ue_wrap::umg;
namespace P  = ue_wrap::profile;
namespace NS = ui::native_screen;
namespace sb = ue_wrap::save_browser;
namespace HR = ui::host_window_rows;

using ue_wrap::FLinearColor;
using HR::FramedRow;

constexpr float kBackupRowH  = 38.f;
constexpr float kBackupListH = 128.f;
constexpr float kPreviewSide = 124.f;   // the game's getShot saves a 1:1 square thumbnail
constexpr int   kMaxBackupRows = 32;

const FLinearColor kText   = NS::Text();
const FLinearColor kAccent = NS::Accent();
const FLinearColor kDim    = NS::Dim();
const FLinearColor kBad    = NS::Bad();
const FLinearColor kBlack  = NS::Black();

void* g_newWorldPanel = nullptr;
void* g_saveInfoPanel = nullptr;
void* g_previewImg    = nullptr;
void* g_previewEmpty  = nullptr;
void* g_infoTitle     = nullptr;
void* g_infoMeta      = nullptr;
void* g_infoVersion   = nullptr;
void* g_backupHeading = nullptr;
void* g_backupList    = nullptr;

// What a backup row shows, copied when the list is synced: the rows are repainted on every hover
// change, and the save list they came from is replaced under them on every scan.
struct BackupItem {
    std::wstring slot;
    bool         isMain   = false;
    bool         conflict = false;
};
std::vector<FramedRow>  g_backupRows;
std::vector<BackupItem> g_items;
NS::HoverTracker        g_backupHover;
int                     g_visibleBackups = 0;
int                     g_hoverBackup    = -1;

// Empty is the main save (also an orphan backup's own single row).
std::wstring g_selectedBackupSlot;

// -1 unknown, 0 the New game panel, 1 a save's details: the latch that keeps a sync on an unchanged
// panel from dispatching its visibility again.
int g_panel = -1;

// The slot whose screenshot the image shows now; empty is none. `g_previewKnown` separates "nothing
// shown yet" from "no save chosen".
std::wstring g_previewLoadedSlot;
bool         g_previewKnown = false;

void ShowPreview(void* tex) {
    if (g_previewImg) {
        U::SetImageTexture(g_previewImg, tex, false);
        E::SetWidgetVisibility(g_previewImg, tex ? 0 : 1);
    }
    if (g_previewEmpty) E::SetWidgetVisibility(g_previewEmpty, tex ? 1 : 0);
}

// The screenshot the game stored in the save, if it stored one; latched on the slot, so a sync that
// changes nothing reads no file.
void SyncPreviewImage(const sb::SaveInfo* target) {
    const std::wstring want = target ? target->slot : std::wstring();
    if (g_previewKnown && g_previewLoadedSlot == want) return;
    g_previewKnown      = true;
    g_previewLoadedSlot = want;
    if (!target) { ShowPreview(nullptr); return; }

    std::vector<uint8_t> bytes;
    void* tex = nullptr;
    if (ue_wrap::gvas_meta::ReadSlotPreview(sb::SaveGamesDir() + target->slot + L".sav", bytes) &&
        !bytes.empty())
        tex = U::CreateTextureFromImageBytes(bytes.data(), bytes.size());
    ShowPreview(tex);
}

bool SetPanel(int which) {
    if (g_panel == which) return false;
    g_panel = which;
    if (g_newWorldPanel) E::SetWidgetVisibility(g_newWorldPanel, which == 0 ? 0 : 1);
    if (g_saveInfoPanel) E::SetWidgetVisibility(g_saveInfoPanel, which == 1 ? 0 : 1);
    return true;
}

}  // namespace

bool Build(void* detailCol) {
    // Sub-panel A: New game (the heading only; the world's name and mode are not chosen here).
    g_newWorldPanel = NS::Spawn(L"VerticalBox", detailCol);
    if (!g_newWorldPanel) return false;
    NS::AddVFill(detailCol, g_newWorldPanel, 1.f, NS::kFill, NS::kFill);
    NS::AddText(g_newWorldPanel, L"NEW WORLD", 15, kAccent, NS::kJustLeft, 0.f);

    // Sub-panel B: a save's details, its 1:1 screenshot and its backups.
    g_saveInfoPanel = NS::Spawn(L"VerticalBox", detailCol);
    if (!g_saveInfoPanel) return false;
    NS::AddVFill(detailCol, g_saveInfoPanel, 1.f, NS::kFill, NS::kFill);

    void* infoTopRow = NS::Spawn(L"HorizontalBox", g_saveInfoPanel);
    if (!infoTopRow) return false;
    if (void* s = NS::AddVFill(g_saveInfoPanel, infoTopRow, 0.f, NS::kFill, NS::kTop))
        NS::SetSlotPadding(s, P::off::UVerticalBoxSlot_Padding, 0.f, 0.f, 0.f, 4.f);

    void* previewBox = NS::Spawn(L"SizeBox", infoTopRow);
    void* previewOvl = previewBox ? NS::AddFramedBox(previewBox, kBlack, HR::kBorderPx) : nullptr;
    if (!previewBox || !previewOvl) return false;
    U::SetSizeBoxWidth(previewBox, kPreviewSide);
    U::SetSizeBoxHeight(previewBox, kPreviewSide);
    g_previewImg   = NS::Spawn(L"Image", previewOvl);
    g_previewEmpty = NS::AddText(previewOvl, L"No preview", 13, kDim, NS::kJustCenter, 0.f);
    if (!g_previewImg) return false;
    E::SetWidgetVisibility(g_previewImg, 1);
    if (void* s = U::AddChild(previewOvl, g_previewImg)) {
        U::SetSlotAlign(s, P::off::UOverlaySlot_HAlign, P::off::UOverlaySlot_VAlign,
                        NS::kFill, NS::kFill);
        NS::SetSlotPadding(s, P::off::UOverlaySlot_Padding,
                           HR::kBorderPx, HR::kBorderPx, HR::kBorderPx, HR::kBorderPx);
    }
    if (g_previewEmpty) {
        if (void* ts = NS::SlotOf(g_previewEmpty))
            U::SetSlotAlign(ts, P::off::UOverlaySlot_HAlign, P::off::UOverlaySlot_VAlign,
                            NS::kCenter, NS::kCenter);
    }
    U::SetContent(previewBox, previewOvl);
    if (void* s = NS::AddHFill(infoTopRow, previewBox, 0.f, NS::kLeft, NS::kTop))
        NS::SetSlotPadding(s, P::off::UHorizontalBoxSlot_Padding, 0.f, 0.f, 10.f, 0.f);

    void* metaCol = NS::Spawn(L"VerticalBox", infoTopRow);
    if (!metaCol) return false;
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
    void* bkOvl = bkBox ? NS::AddFramedBox(bkBox, kBlack, HR::kBorderPx) : nullptr;
    g_backupList = bkOvl ? NS::Spawn(L"ScrollBox", bkOvl) : nullptr;
    if (!bkBox || !bkOvl || !g_backupList) return false;
    U::SetSizeBoxHeight(bkBox, kBackupListH);
    if (void* s = U::AddChild(bkOvl, g_backupList)) {
        U::SetSlotAlign(s, P::off::UOverlaySlot_HAlign, P::off::UOverlaySlot_VAlign,
                        NS::kFill, NS::kFill);
        NS::SetSlotPadding(s, P::off::UOverlaySlot_Padding,
                           NS::kNativeRingPx, NS::kNativeRingPx, NS::kNativeRingPx, NS::kNativeRingPx);
    }
    U::SetContent(bkBox, bkOvl);
    NS::AddVFill(g_saveInfoPanel, bkBox, 1.f, NS::kFill, NS::kFill);
    // The details start hidden: the window opens on New game.
    E::SetWidgetVisibility(g_saveInfoPanel, 1);
    return true;
}

void Forget() {
    g_newWorldPanel = nullptr; g_saveInfoPanel = nullptr;
    g_previewImg = nullptr; g_previewEmpty = nullptr;
    g_infoTitle = nullptr; g_infoMeta = nullptr; g_infoVersion = nullptr;
    g_backupHeading = nullptr; g_backupList = nullptr;
    g_backupRows.clear();
    g_items.clear();
    g_backupHover.Reset();
    g_visibleBackups = 0;
    g_hoverBackup    = -1;
    g_selectedBackupSlot.clear();
    g_panel = -1;
    g_previewLoadedSlot.clear();
    g_previewKnown = false;
}

void BecameLive() {
    g_backupHover.Reset();
    g_hoverBackup = -1;
}

const sb::SaveInfo* Target(const sb::SaveInfo& parent) {
    if (!g_selectedBackupSlot.empty()) {
        for (const sb::SaveInfo& b : parent.backups)
            if (b.slot == g_selectedBackupSlot) return &b;
    }
    return &parent;
}

void SelectionChanged() {
    g_selectedBackupSlot.clear();
    g_backupHover.Reset();
    g_hoverBackup = -1;
}

bool Sync(const sb::SaveInfo* parent) {
    if (!parent) {
        const bool switched = SetPanel(0);
        g_visibleBackups = 0;
        g_hoverBackup = -1;
        SyncPreviewImage(nullptr);
        return switched;
    }
    SetPanel(1);

    // A backup chosen earlier that the rescan no longer lists falls back to the main save.
    if (!g_selectedBackupSlot.empty()) {
        bool found = false;
        for (const sb::SaveInfo& b : parent->backups) found = found || b.slot == g_selectedBackupSlot;
        if (!found) g_selectedBackupSlot.clear();
    }
    const sb::SaveInfo* active = Target(*parent);
    SyncPreviewImage(active);

    std::wstring title = parent->displayName.empty() ? parent->slot : parent->displayName;
    if (active != parent)
        title += L"  [" + (active->displayName.empty() ? active->slot : active->displayName) + L"]";
    HR::SetText(g_infoTitle, title, kAccent);

    wchar_t metaBuf[256];
    std::swprintf(metaBuf, 256, L"%ls  |  Day %d\n%d pts  |  HP %.0f/%.0f",
                  active->modeLabel.empty() ? L"Unknown" : active->modeLabel.c_str(),
                  active->day, active->points, active->health, active->maxHealth);
    HR::SetText(g_infoMeta, metaBuf, kText);

    const std::wstring ver = active->version.empty() ? L"unknown" : active->version;
    if (active->versionConflict)
        HR::SetText(g_infoVersion, L"Version mismatch:\nsave " + ver + L" != game " + sb::GameVersion(), kBad);
    else
        HR::SetText(g_infoVersion, L"Version: " + ver + L" (ok)", kDim);

    // The folder's rows in the game's own order (the main row and its backups sorted by saved date).
    const std::vector<const sb::SaveInfo*> folder = sb::FolderRows(*parent);
    const int total = static_cast<int>(folder.size());
    const int want  = total > kMaxBackupRows ? kMaxBackupRows : total;
    g_visibleBackups = want;
    g_items.clear();
    while (static_cast<int>(g_backupRows.size()) < want)
        g_backupRows.push_back(HR::BuildFramedRow(g_backupList, kBackupRowH, 0.54f, 0.21f, 0.25f,
                                                  14, 13, NS::kJustRight, NS::kListGapPx));

    wchar_t hdr[64];
    std::swprintf(hdr, 64, L"BACKUPS (%zu)", parent->backups.size());
    HR::SetText(g_backupHeading, hdr, kAccent);

    for (int i = 0; i < static_cast<int>(g_backupRows.size()); ++i) {
        const bool live = i < want;
        const FramedRow& row = g_backupRows[static_cast<size_t>(i)];
        if (row.box) E::SetWidgetVisibility(row.box, live ? 0 : 1);
        if (!live) continue;
        const sb::SaveInfo& r = *folder[static_cast<size_t>(i)];
        BackupItem it;
        it.slot     = r.slot;
        it.isMain   = &r == parent;
        it.conflict = r.versionConflict;
        g_items.push_back(std::move(it));

        const std::wstring name = r.displayName.empty() ? r.slot : r.displayName;
        HR::SetText(row.a, (&r == parent && !parent->isBackup) ? L"[Main] Current save" : name, kText);
        HR::SetText(row.b, L"day " + std::to_wstring(r.day), kDim);
        HR::SetText(row.c, r.versionConflict ? (r.version.empty() ? L"unk!" : r.version)
                                             : (std::to_wstring(r.points) + L" pts"),
                    r.versionConflict ? kBad : kDim);
    }
    return true;
}

void Repaint() {
    for (int i = 0; i < g_visibleBackups && i < static_cast<int>(g_items.size()) &&
                    i < static_cast<int>(g_backupRows.size()); ++i) {
        const BackupItem& it = g_items[static_cast<size_t>(i)];
        const bool sel = it.isMain ? g_selectedBackupSlot.empty() : it.slot == g_selectedBackupSlot;
        HR::PaintRow(g_backupRows[static_cast<size_t>(i)], sel, g_hoverBackup == i, it.conflict,
                     it.isMain);
    }
}

bool PollHover(bool saveChosen) {
    return saveChosen && g_backupHover.Poll(g_backupList, g_visibleBackups);
}

bool ResolveHover(bool saveChosen) {
    const int prev = g_hoverBackup;
    g_hoverBackup = (saveChosen && g_backupHover.Index() >= 0) ? g_backupHover.Index() : -1;
    return g_hoverBackup != prev;
}

bool HandleClick(const sb::SaveInfo& parent) {
    if (g_hoverBackup < 0 || g_hoverBackup >= g_visibleBackups ||
        g_hoverBackup >= static_cast<int>(g_items.size()))
        return false;
    const BackupItem& it = g_items[static_cast<size_t>(g_hoverBackup)];
    g_selectedBackupSlot = it.isMain ? std::wstring() : it.slot;
    Sync(&parent);
    return true;
}

}  // namespace ui::host_window_details
