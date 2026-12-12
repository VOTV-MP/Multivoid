// coop/dev/host_window_drill_read.cpp -- see host_window_drill_read.h.

#include "host_window_drill_read.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/gvas_meta.h"
#include "ue_wrap/engine/image_header.h"
#include "ue_wrap/engine/save_browser.h"
#include "ue_wrap/engine/umg_build.h"
#include "ui/host_window_native.h"

#include <cstdint>
#include <vector>

namespace coop::dev::host_window_drill::read {
namespace {

namespace HW = ui::host_window_native;
namespace SB = ue_wrap::save_browser;
namespace U  = ue_wrap::umg;

}  // namespace

bool LaidOut(void* widget) {
    ue_wrap::FVector2D tl{}, sz{};
    return widget && U::WidgetScreenRect(widget, tl, sz) && sz.X >= 1.f && sz.Y >= 1.f;
}

int PickSaveWithPreview(PreviewPick& out) {
    for (int i = 0; i < HW::SaveRowCount(); ++i) {
        const std::wstring slot = HW::SaveRowSlot(i);
        std::vector<uint8_t> bytes;
        int32_t w = 0, h = 0;
        if (slot.empty() || !ue_wrap::gvas_meta::ReadSlotPreview(SB::SaveGamesDir() + slot + L".sav", bytes) ||
            !ue_wrap::image_header::PixelSize(bytes.data(), bytes.size(), w, h))
            continue;
        out.slot = slot;
        out.w = w;
        out.h = h;
        return i;
    }
    return -1;
}

ScrollSeen SeeScroll(void* row, void* list) {
    ScrollSeen s;
    ue_wrap::FVector2D rtl{}, rsz{}, ltl{}, lsz{};
    s.rowLaidOut  = row && U::WidgetScreenRect(row, rtl, rsz) && rsz.Y >= 1.f;
    s.listLaidOut = list && U::WidgetScreenRect(list, ltl, lsz) && lsz.Y >= 1.f;
    if (list) { U::ScrollOffset(list, s.offset); U::ScrollOffsetOfEnd(list, s.end); }
    s.rowTop = rtl.Y; s.rowBottom = rtl.Y + rsz.Y;
    s.viewTop = ltl.Y; s.viewBottom = ltl.Y + lsz.Y;
    s.inView = s.rowLaidOut && s.listLaidOut && s.rowTop >= s.viewTop - 2.f && s.rowBottom <= s.viewBottom + 2.f;
    return s;
}

void LogScrollChange(const ScrollSeen& s, bool asked) {
    static long last[2] = {-1, -1};
    const long now[2] = {static_cast<long>(s.end),
                         (s.rowLaidOut ? 1 : 0) | (s.listLaidOut ? 2 : 0) | (asked ? 4 : 0) | (s.inView ? 8 : 0)};
    if (now[0] == last[0] && now[1] == last[1]) return;
    last[0] = now[0];
    last[1] = now[1];
    UE_LOGI("host-window: scroll -- list offset %.1f of %.1f; row y %.0f..%.0f against view y %.0f..%.0f; row laid out=%d "
            "list laid out=%d in view=%d, asked=%d",
            static_cast<double>(s.offset), static_cast<double>(s.end), static_cast<double>(s.rowTop),
            static_cast<double>(s.rowBottom), static_cast<double>(s.viewTop), static_cast<double>(s.viewBottom),
            s.rowLaidOut ? 1 : 0, s.listLaidOut ? 1 : 0, s.inView ? 1 : 0, asked ? 1 : 0);
}

int FirstBackupRow(std::wstring& slot) {
    for (int i = 0; i < HW::BackupRowCount(); ++i) {
        void* box = nullptr;
        std::wstring s;
        bool isMain = false;
        if (HW::BackupRow(i, box, s, isMain) && !isMain) {
            slot = s;
            return i;
        }
    }
    return -1;
}

}  // namespace coop::dev::host_window_drill::read
