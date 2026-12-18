// ui/host_window_details.cpp -- see ui/host_window_details.h.

#include "ui/host_window_details.h"

#include "coop/dev/host_window_drill.h"   // the red arm that drops the screenshot
#include "coop/text/utf8_codec.h"
#include "l10n/l10n.h"
#include "ui/game_text.h"
#include "ui/host_window_newgame.h"
#include "ui/host_window_rows.h"
#include "ui/native_screen.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/gvas_meta.h"
#include "ue_wrap/engine/umg_build.h"

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>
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
namespace GT = ui::game_text;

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
int                     g_visibleBackups = 0;
int                     g_hoverBackup    = -1;   // set by a row button's hover events
Handler                 g_onPicked       = nullptr;   // the owner's, kept across menu instances

// Empty is the main save (also an orphan backup's own single row).
std::wstring g_selectedBackupSlot;

// -1 unknown, 0 the New game panel, 1 a save's details: the latch that keeps a sync on an unchanged
// panel from dispatching its visibility again.
int g_panel = -1;

// The slot whose screenshot the image shows now, or is being read for; empty is none.
// `g_previewKnown` separates "nothing asked yet" from "no save chosen".
std::wstring g_previewLoadedSlot;
bool         g_previewKnown = false;

// The screenshot's bytes travel from a reader thread to the game thread through one mailbox. The read
// walks the save's property headers (seeking past every other property, a file read per header) and
// takes one block of at most 8 MiB: file I/O the menu tick should not wait on; the image import is an
// engine call and stays on the game thread. `seq` numbers the requests and the newest wins: a request
// that arrives while the reader is busy replaces the one waiting, and the reader never starts a
// read for a request that a newer one has replaced, so at most one thread exists and a slot no longer
// chosen is neither read nor landed. Never destroyed: the reader may still be running when the
// module's statics are.
struct PreviewMail {
    std::mutex           mu;
    uint64_t             seq      = 0;   // the newest request
    uint64_t             readySeq = 0;   // the request whose bytes sit in `bytes` (empty: no screenshot)
    std::vector<uint8_t> bytes;
    bool                 running  = false;   // a reader thread exists
    uint64_t             waitSeq  = 0;       // the request the next read is for, 0 when none waits
    std::wstring         waitPath;
};
PreviewMail& Mail() {
    static PreviewMail* m = new PreviewMail;
    return *m;
}
std::atomic<uint64_t> g_previewReady{0};   // readySeq, read without the lock on every tick
uint64_t g_previewWanted = 0;              // the request this panel is waiting on (game thread)
uint64_t g_previewShown  = 0;              // the request whose result is on screen (game thread)

uint64_t NewPreviewRequest() {
    PreviewMail& m = Mail();
    std::lock_guard<std::mutex> lk(m.mu);
    m.bytes.clear();
    m.waitSeq = 0;   // a waiting request is superseded: nothing is read for it
    return ++m.seq;
}

// The one reader: takes the waiting request, reads it, delivers it when it is still the newest, and
// goes on to the next waiting one; it ends when none waits.
void ReaderLoop() {
    PreviewMail& m = Mail();
    for (;;) {
        uint64_t seq = 0;
        std::wstring path;
        {
            std::lock_guard<std::mutex> lk(m.mu);
            if (m.waitSeq == 0 || m.waitSeq != m.seq) { m.waitSeq = 0; m.running = false; return; }
            seq = m.waitSeq;
            path = std::move(m.waitPath);
            m.waitSeq = 0;
        }
        std::vector<uint8_t> bytes;
        if (!ue_wrap::gvas_meta::ReadSlotPreview(path, bytes)) bytes.clear();
        std::lock_guard<std::mutex> lk(m.mu);
        if (m.seq != seq) continue;   // a newer request took over while this one read
        m.bytes.swap(bytes);
        m.readySeq = seq;
        g_previewReady.store(seq, std::memory_order_release);
    }
}

void ShowPreview(void* tex) {
    if (g_previewImg) {
        U::SetImageTexture(g_previewImg, tex, false);
        E::SetWidgetVisibility(g_previewImg, tex ? 0 : 1);
    }
    if (g_previewEmpty) E::SetWidgetVisibility(g_previewEmpty, tex ? 1 : 0);
}

// The screenshot the game stored in the save, if it stored one. Latched on the slot, so a sync that
// changes nothing asks for nothing; the placeholder shows until the reader's bytes land (Pump).
void SyncPreviewImage(const sb::SaveInfo* target) {
    const std::wstring want = target ? target->slot : std::wstring();
    if (g_previewKnown && g_previewLoadedSlot == want) return;
    g_previewKnown      = true;
    g_previewLoadedSlot = want;
    g_previewWanted     = NewPreviewRequest();
    g_previewShown      = g_previewWanted;   // nothing is owed for no save: the placeholder is the answer
    ShowPreview(nullptr);
    if (!target) return;

    g_previewShown = 0;
    PreviewMail& m = Mail();
    bool start = false;
    {
        std::lock_guard<std::mutex> lk(m.mu);
        m.waitSeq  = g_previewWanted;   // replaces a request that was still waiting
        m.waitPath = sb::SaveGamesDir() + target->slot + L".sav";
        start = !m.running;
        m.running = true;
    }
    if (start) std::thread(&ReaderLoop).detach();
}

bool SetPanel(int which) {
    if (g_panel == which) return false;
    g_panel = which;
    if (g_newWorldPanel) E::SetWidgetVisibility(g_newWorldPanel, which == 0 ? 0 : 1);
    if (g_saveInfoPanel) E::SetWidgetVisibility(g_saveInfoPanel, which == 1 ? 0 : 1);
    return true;
}

// One backup row's skin: selection is the fill, the pointer lights the frame and the text.
void PaintBackup(int i) {
    if (i < 0 || i >= g_visibleBackups || i >= static_cast<int>(g_items.size()) ||
        i >= static_cast<int>(g_backupRows.size()))
        return;
    const BackupItem& it = g_items[static_cast<size_t>(i)];
    const bool sel = it.isMain ? g_selectedBackupSlot.empty() : it.slot == g_selectedBackupSlot;
    HR::PaintRow(g_backupRows[static_cast<size_t>(i)], sel, g_hoverBackup == i, it.conflict, it.isMain);
}

// The row whose button is `widget`, or -1. Only the shown rows answer: a collapsed row's event is stale.
int BackupOf(void* widget) {
    if (!widget) return -1;
    const int n = (std::min)(g_visibleBackups, static_cast<int>((std::min)(g_items.size(), g_backupRows.size())));
    for (int i = 0; i < n; ++i)
        if (g_backupRows[static_cast<size_t>(i)].btn == widget) return i;
    return -1;
}

// A click chooses the row's save as what Next hosts, and the owner re-syncs what depends on it.
void OnBackupClicked(void* widget, void* /*params*/) {
    const int i = BackupOf(widget);
    if (i < 0) return;
    const BackupItem& it = g_items[static_cast<size_t>(i)];
    g_selectedBackupSlot = it.isMain ? std::wstring() : it.slot;
    if (g_onPicked) g_onPicked();
}

void OnBackupHovered(void* widget, void* /*params*/) {
    const int i = BackupOf(widget);
    if (i < 0 || i == g_hoverBackup) return;
    const int prev = g_hoverBackup;
    g_hoverBackup = i;
    PaintBackup(prev);
    PaintBackup(i);
}

// An unhover clears the hover only while it is still that row's: the next row's hover may have come first.
void OnBackupUnhovered(void* widget, void* /*params*/) {
    const int i = BackupOf(widget);
    if (i < 0 || i != g_hoverBackup) return;
    g_hoverBackup = -1;
    PaintBackup(i);
}

// Every event row of the backup rows, dropped before their widgets are forgotten: a row left in the table would keep
// answering for a widget that died with its menu. Touches no engine object.
void UnbindRows() {
    for (const FramedRow& r : g_backupRows) HR::Unbind(r.btn);
}

}  // namespace

void SetPickedHandler(Handler onPicked) { g_onPicked = onPicked; }

bool Build(void* detailCol) {
    // Sub-panel A: New game, the heading over the world's name and mode (ui/host_window_newgame).
    g_newWorldPanel = NS::Spawn(L"VerticalBox", detailCol);
    if (!g_newWorldPanel) return false;
    NS::AddVFill(detailCol, g_newWorldPanel, 1.f, NS::kFill, NS::kFill);
    NS::AddText(g_newWorldPanel, HR::Wide(l10n::T("NEW WORLD")).c_str(), 15, kAccent, NS::kJustLeft, 0.f);
    if (!ui::host_window_newgame::Build(g_newWorldPanel)) return false;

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
    g_previewEmpty = NS::AddText(previewOvl, HR::Wide(l10n::T("No preview")).c_str(), 13, kDim,
                                 NS::kJustCenter, 0.f);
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
    NS::AddText(metaCol, HR::Wide(l10n::T("SAVE DETAILS")).c_str(), 14, kAccent, NS::kJustLeft, 0.f);
    g_infoTitle   = NS::AddText(metaCol, L"", 16, kText, NS::kJustLeft, 0.f);
    g_infoMeta    = NS::AddText(metaCol, L"", 13, kDim,  NS::kJustLeft, 0.f);
    g_infoVersion = NS::AddText(metaCol, L"", 13, kDim,  NS::kJustLeft, 0.f);
    if (g_infoTitle)   U::SetClipping(g_infoTitle, 1);
    if (g_infoMeta)    U::SetAutoWrapText(g_infoMeta, true);
    if (g_infoVersion) U::SetAutoWrapText(g_infoVersion, true);

    g_backupHeading = NS::AddText(g_saveInfoPanel, HR::Wide(l10n::T("BACKUPS")).c_str(), 14, kAccent,
                                  NS::kJustLeft, 0.f);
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
    UnbindRows();
    g_backupRows.clear();
    g_items.clear();
    g_visibleBackups = 0;
    g_hoverBackup    = -1;
    g_selectedBackupSlot.clear();
    g_panel = -1;
    g_previewLoadedSlot.clear();
    g_previewKnown = false;
    // A reader still running for the menu that went is answered by nobody (and a waiting read is dropped).
    g_previewWanted = NewPreviewRequest();
    g_previewShown  = g_previewWanted;
}

int BackupRowCount() { return g_visibleBackups; }
bool BackupRow(int index, void*& box, std::wstring& slot, bool& isMain) {
    if (index < 0 || index >= g_visibleBackups || index >= static_cast<int>(g_items.size()) ||
        index >= static_cast<int>(g_backupRows.size()))
        return false;
    box    = g_backupRows[static_cast<size_t>(index)].box;
    slot   = g_items[static_cast<size_t>(index)].slot;
    isMain = g_items[static_cast<size_t>(index)].isMain;
    return box != nullptr;
}

void* PreviewImage() { return g_previewImg; }
bool  PreviewSettled() { return g_previewShown == g_previewWanted; }

void Pump() {
    // Two atomic loads on a tick with nothing owed.
    if (g_previewShown == g_previewWanted ||
        g_previewReady.load(std::memory_order_acquire) != g_previewWanted)
        return;
    std::vector<uint8_t> bytes;
    {
        PreviewMail& m = Mail();
        std::lock_guard<std::mutex> lk(m.mu);
        if (m.readySeq != g_previewWanted || m.seq != g_previewWanted) return;
        bytes.swap(m.bytes);
    }
    g_previewShown = g_previewWanted;
    if (bytes.empty()) return;   // the save holds no screenshot: the placeholder stays
    // The drill's red arm: the bytes are dropped, the request answered, and the image left without a texture.
    if (coop::dev::host_window_drill::Disabled(coop::dev::host_window_drill::Fix::PreviewImport)) return;
    ShowPreview(U::CreateTextureFromImageBytes(bytes.data(), bytes.size()));
}

void BecameLive() {
    const int prev = g_hoverBackup;
    g_hoverBackup = -1;
    PaintBackup(prev);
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

    char line[320];
    const std::string mode = active->modeLabel.empty() ? std::string(l10n::T("Unknown"))
                                                       : coop::text::ToUtf8(GT::Mode(active->modeLabel));
    l10n::Fmt(line, sizeof(line), l10n::T("%1$s  |  Day %2$d\n%3$d pts  |  HP %4$.0f/%5$.0f"),
              mode.c_str(), active->day, active->points, active->health, active->maxHealth);
    HR::SetText(g_infoMeta, HR::Wide(line), kText);

    const std::string ver = active->version.empty() ? std::string(l10n::T("unknown"))
                                                    : coop::text::ToUtf8(active->version);
    if (active->versionConflict) {
        l10n::Fmt(line, sizeof(line), l10n::T("Version mismatch:\nsave %1$s != game %2$s"), ver.c_str(),
                  coop::text::ToUtf8(sb::GameVersion()).c_str());
        HR::SetText(g_infoVersion, HR::Wide(line), kBad);
    } else {
        l10n::Fmt(line, sizeof(line), l10n::T("Version: %s (ok)"), ver.c_str());
        HR::SetText(g_infoVersion, HR::Wide(line), kDim);
    }

    // The folder's rows in the game's own order (the main row and its backups sorted by saved date).
    const std::vector<const sb::SaveInfo*> folder = sb::FolderRows(*parent);
    const int total = static_cast<int>(folder.size());
    const int want  = total > kMaxBackupRows ? kMaxBackupRows : total;
    g_visibleBackups = want;
    // A row that fell out of the shown range took its hover with it.
    if (g_hoverBackup >= want) g_hoverBackup = -1;
    g_items.clear();
    while (static_cast<int>(g_backupRows.size()) < want) {
        FramedRow row = HR::BuildFramedRow(g_backupList, kBackupRowH, 0.54f, 0.21f, 0.25f,
                                           14, 13, NS::kJustRight, NS::kListGapPx);
        // Bound as built, so a refused bind leaves a row that draws nothing and answers nothing, skipped like a failed build.
        if (row.btn && !HR::BindEvents(row.btn, &OnBackupClicked, &OnBackupHovered, &OnBackupUnhovered)) {
            HR::Unbind(row.btn);
            UE_LOGE("host_window_details: a backup row's events could not be bound -- the row stays empty");
            row = FramedRow{};
        }
        g_backupRows.push_back(row);
    }

    l10n::Fmt(line, sizeof(line), l10n::T("BACKUPS (%llu)"),
              static_cast<unsigned long long>(parent->backups.size()));
    HR::SetText(g_backupHeading, HR::Wide(line), kAccent);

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
        HR::SetText(row.a, (&r == parent && !parent->isBackup) ? HR::Wide(l10n::T("[Main] Current save"))
                                                               : name, kText);
        l10n::Fmt(line, sizeof(line), l10n::T("day %d"), r.day);
        HR::SetText(row.b, HR::Wide(line), kDim);
        if (r.versionConflict) {
            HR::SetText(row.c, r.version.empty() ? HR::Wide(l10n::T("unk!")) : r.version, kBad);
        } else {
            l10n::Fmt(line, sizeof(line), l10n::T("%d pts"), r.points);
            HR::SetText(row.c, HR::Wide(line), kDim);
        }
    }
    return true;
}

void Repaint() {
    for (int i = 0; i < g_visibleBackups; ++i) PaintBackup(i);
}

}  // namespace ui::host_window_details
