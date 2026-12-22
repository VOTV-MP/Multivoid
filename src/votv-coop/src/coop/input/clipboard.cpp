// coop/input/clipboard.cpp -- see coop/input/clipboard.h.

#include "coop/input/clipboard.h"

#include "coop/input/game_window_proc.h"
#include "ue_wrap/core/log.h"

#include <windows.h>

#include <cstring>

namespace coop::input::clipboard {
namespace {

// The pending clocks. g_nextDue is the earliest of the two deadlines, or 0 when nothing is
// pending, so an idle Tick is one compare. Game thread only.
ULONGLONG g_clearDue = 0;
unsigned g_clearsDone = 0;      // the drill reads these two as the clear's events
unsigned g_clearsSkipped = 0;
ULONGLONG g_labelDue = 0;
ULONGLONG g_nextDue = 0;
bool      g_busySaid = false;   // the busy clipboard is said once per clear
void (*g_onLabelDue)() = nullptr;

void Recompute() {
    g_nextDue = 0;
    if (g_clearDue != 0) g_nextDue = g_clearDue;
    if (g_labelDue != 0 && (g_nextDue == 0 || g_labelDue < g_nextDue)) g_nextDue = g_labelDue;
}

// A global block holding `bytes` bytes copied from `src` (zero-filled when src is null).
HGLOBAL MakeBlock(const void* src, SIZE_T bytes) {
    HGLOBAL h = ::GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (!h) return nullptr;
    void* p = ::GlobalLock(h);
    if (!p) {
        ::GlobalFree(h);
        return nullptr;
    }
    if (src) ::memcpy(p, src, bytes);
    else ::memset(p, 0, bytes);
    ::GlobalUnlock(h);
    return h;
}

// Sets one marker format whose payload is a DWORD of zero. The clipboard owns the block once
// SetClipboardData accepts it.
bool SetMarker(const wchar_t* name) {
    const UINT fmt = ::RegisterClipboardFormatW(name);
    if (fmt == 0) return false;
    HGLOBAL h = MakeBlock(nullptr, sizeof(DWORD));
    if (!h) return false;
    if (!::SetClipboardData(fmt, h)) {
        ::GlobalFree(h);
        return false;
    }
    return true;
}

}  // namespace

CopyResult CopyText(const std::wstring& text, void (*onLabelDue)(), Wipe wipe) {
    HWND hwnd = static_cast<HWND>(game_window_proc::Hwnd());
    if (!hwnd) return CopyResult::Failed;
    if (!::OpenClipboard(hwnd)) return CopyResult::Busy;
    bool ok = ::EmptyClipboard() != FALSE;
    if (ok) {
        const SIZE_T bytes = (text.size() + 1) * sizeof(wchar_t);
        HGLOBAL h = MakeBlock(text.c_str(), bytes);
        if (!h || !::SetClipboardData(CF_UNICODETEXT, h)) {
            if (h) ::GlobalFree(h);
            ok = false;
        }
    }
    if (ok) {
        ok = SetMarker(kFormatExcludeMonitor);
        ok = SetMarker(kFormatNoHistory) && ok;
        ok = SetMarker(kFormatNoCloud) && ok;
    }
    ::CloseClipboard();
    if (!ok) {
        UE_LOGW("clipboard: a write was refused");
        return CopyResult::Failed;
    }
    const ULONGLONG now = ::GetTickCount64();
    g_busySaid = false;
    g_clearDue = wipe == Wipe::AfterTime ? now + kClearAfterMs : 0;
    g_onLabelDue = onLabelDue;
    g_labelDue = onLabelDue ? now + kLabelAfterMs : 0;
    Recompute();
    if (wipe == Wipe::AfterTime) UE_LOGI("clipboard: copied, clear in %u ms", kClearAfterMs);
    else UE_LOGI("clipboard: copied, no clear");
    return CopyResult::Ok;
}

void Tick() {
    if (g_nextDue == 0) return;
    const ULONGLONG now = ::GetTickCount64();
    if (now < g_nextDue) return;
    if (g_labelDue != 0 && now >= g_labelDue) {
        g_labelDue = 0;
        void (*cb)() = g_onLabelDue;
        g_onLabelDue = nullptr;
        if (cb) cb();
    }
    if (g_clearDue != 0 && now >= g_clearDue) {
        // Wipe only our own write. Our copy's EmptyClipboard made the game window the clipboard's owner, and any
        // later write by another program (or by this process under another window) makes that writer the owner,
        // so the owner read with the clipboard open says whether the content is still ours. The sequence number
        // cannot say it: closing the clipboard after our own write advances it. A clipboard another process holds
        // is the moment a manager is reading it, so the clear stays due and every Tick tries again.
        HWND hwnd = static_cast<HWND>(game_window_proc::Hwnd());
        if (hwnd && ::OpenClipboard(hwnd)) {
            g_clearDue = 0;
            if (::GetClipboardOwner() == hwnd) {
                ::EmptyClipboard();
                ++g_clearsDone;
                UE_LOGI("clipboard: cleared after the copy's time");
            } else {
                ++g_clearsSkipped;
                UE_LOGI("clipboard: clear skipped, the clipboard changed since the copy");
            }
            ::CloseClipboard();
        } else if (!g_busySaid) {
            g_busySaid = true;
            UE_LOGW("clipboard: the clipboard is busy -- the clear retries on every tick until it can open it");
        }
    }
    Recompute();
}

unsigned ClearsDone() { return g_clearsDone; }
unsigned ClearsSkipped() { return g_clearsSkipped; }

}  // namespace coop::input::clipboard
