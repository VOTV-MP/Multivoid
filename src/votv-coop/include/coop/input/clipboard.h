// coop/input/clipboard.h -- put text on the system clipboard from the game thread. Beside the
// window primitives (game_window_proc) because the clipboard is opened with the game window's
// handle.
//
// A copy carries three marker formats that keep the text out of the clipboard history, the
// cloud clipboard and clipboard monitors. A secret, the join code, is also cleared again after
// kClearAfterMs, but only when the clipboard still holds what this module wrote (the game window
// is still its owner), so something the player copied afterwards is never wiped; a text that is
// no secret stays. Tick drives both clocks; they are stated clocks, nothing announces "time
// passed".

#pragma once

#include <cstdint>
#include <string>

namespace coop::input::clipboard {

enum class CopyResult {
    Ok,      // the text is on the clipboard
    Busy,    // another process holds the clipboard: no retry, the caller says "try again"
    Failed,  // no window to own the clipboard, or the system refused a write
};

// Whether a copied text is wiped again: a secret is, after kClearAfterMs; anything else stays.
enum class Wipe { AfterTime, Never };

constexpr unsigned kClearAfterMs = 60000;
constexpr unsigned kLabelAfterMs = 2000;

// The names of the registered marker formats a copy sets, shared with the drill that checks them.
constexpr const wchar_t* kFormatExcludeMonitor = L"ExcludeClipboardContentFromMonitorProcessing";
constexpr const wchar_t* kFormatNoHistory = L"CanIncludeInClipboardHistory";
constexpr const wchar_t* kFormatNoCloud = L"CanUploadToCloudClipboard";

// Replace the clipboard's content with `text` (UTF-16, CF_UNICODETEXT). `onLabelDue`, when
// set, is called once by Tick kLabelAfterMs after an Ok copy. Wipe::Never also drops a wipe an
// earlier copy left pending, since that copy's text is gone. Game thread. Never blocks and never
// retries; the text is not kept and not logged.
CopyResult CopyText(const std::wstring& text, void (*onLabelDue)() = nullptr, Wipe wipe = Wipe::AfterTime);

// Fires the label callback and the 60 s clear when due. One compare while neither is pending. A clear that finds the clipboard
// busy stays due and is tried again on every Tick, until it empties the clipboard or the owner says it changed.
// Game thread, from the world tick.
void Tick();

// [dev] How many 60 s clears emptied the clipboard and how many were left alone because it had changed: the drill's events.
unsigned ClearsDone();
unsigned ClearsSkipped();

}  // namespace coop::input::clipboard
