// ui/overlay_diag.cpp -- see ui/overlay_diag.h.

#include "ui/overlay_diag.h"

#include "coop/dev/input_focus_probe.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"

#include <atomic>

namespace ui::overlay_diag {

void NoteWndProcThread() {
    static std::atomic<bool> sLogged{false};
    if (sLogged.load(std::memory_order_relaxed)) return;
    // `IsGameThread()` is false BOTH on a genuine worker AND before the ProcessEvent
    // detour has ever run (the id is 0 then), and the first window messages arrive during
    // bring-up. Latching on that would record "not the game thread" for a reason that has
    // nothing to do with the question. So wait for a DEFINITIVE answer -- one of the two
    // predicates true -- and only then latch. Until then this costs one relaxed load.
    const bool yes = ue_wrap::game_thread::IsGameThread();
    const bool no  = ue_wrap::game_thread::IsDefinitelyOffGameThread();
    if (!yes && !no) return;  // id not known yet; ask again on the next message
    sLogged.store(true, std::memory_order_relaxed);
    UE_LOGI("gate3: game window proc thread=%lu isGameThread=%d definitelyOff=%d",
            ::GetCurrentThreadId(), (int)yes, (int)no);
}

// M4: TranslateMessage queues WM_CHAR from a WM_KEYDOWN BEFORE DispatchMessage ever
// reaches the window procedure, so swallowing the keydown cannot stop the char existing.
// This records, for every key message, what arrived and what we did with it -- so "which
// message does the reporter actually lose" stops being inferred from the keydown gate.
void NoteKeyMsg(UINT msg, WPARAM wParam, const char* verdict, KeyGates gates) {
    if (!coop::dev::input_focus_probe::IsArmed()) return;
    // The window filter passes every message it lets by; only key messages are the subject here.
    if (msg != WM_KEYDOWN && msg != WM_KEYUP && msg != WM_CHAR &&
        msg != WM_SYSKEYDOWN && msg != WM_SYSKEYUP) return;
    const char* kind = msg == WM_KEYDOWN ? "KEYDOWN" : msg == WM_KEYUP ? "KEYUP"
                     : msg == WM_CHAR ? "CHAR" : msg == WM_SYSKEYDOWN ? "SYSKEYDOWN"
                     : "SYSKEYUP";
    UE_LOGI("key_probe: %s wParam=0x%02X ('%c') -> %s  [chat=%d pause=%d]",
            kind, (unsigned)wParam,
            (wParam >= 32 && wParam < 127) ? (char)wParam : '.', verdict,
            (int)gates.chat, (int)gates.pause);
}

}  // namespace ui::overlay_diag
