// coop/dev/click_trace.cpp -- see coop/dev/click_trace.h.

#include "coop/dev/click_trace.h"

#include "coop/dev/drill_cursor.h"
#include "coop/dev/game_window.h"
#include "ui/native_pointer.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/widget_state.h"

#include <windows.h>

#include <cstdint>
#include <cstdio>
#include <string>

namespace coop::dev::click_trace {
namespace {

namespace U = ue_wrap::umg;

// What the target read at one moment: 1 yes, 0 no, -1 not readable.
struct Reading {
    int hovered = -1, pressed = -1, capture = -1;
};

constexpr int kMaxEvents = 8;
struct Event {
    unsigned  msg = 0;
    uintptr_t wParam = 0;
    intptr_t  lParam = 0;   // of WM_CAPTURECHANGED: the window that took the mouse
    uint64_t  ms = 0;   // since the button-down arrived
};

struct Trace {
    ue_wrap::CachedObjRef target;
    bool     hasTarget = false;
    bool     downSeen = false, upSeen = false, told = false;
    uint64_t downMs = 0, upMs = 0;
    Reading  landed, atUp;
    int      moves = 0;               // a hand's own WM_MOUSEMOVE
    int      events = 0;              // the others, the first kMaxEvents kept
    Event    event[kMaxEvents];
    int      frontLanded = -1;        // the game window was the foreground window at the landing: 1 yes, 0 no, -1 no landing seen
    bool     front = false;           // and at the release
    bool     cursorRead = false;
    long     cursorX = 0, cursorY = 0;   // the OS cursor, not the held pointer
    long long inputAgeMs = -1;        // since a person last touched the mouse or the keyboard, -1 not readable
};
Trace g_t;

bool InFront() { return ::GetForegroundWindow() == coop::dev::game_window::GameWindow(); }

// The release is read inside the window procedure: a dispatch there would first run the posted tasks, and with them a drill's next
// step, before the game has seen the release.
Reading Read() {
    const ue_wrap::game_thread::DrainHold hold;
    Reading r;
    void* w = g_t.target.Get();
    bool b = false;
    if (U::WidgetIsHovered(w, b)) r.hovered = b ? 1 : 0;
    if (U::ButtonIsPressed(w, b)) r.pressed = b ? 1 : 0;
    if (U::WidgetHasMouseCapture(w, b)) r.capture = b ? 1 : 0;
    return r;
}

const char* NameOf(unsigned msg) {
    switch (msg) {
    case WM_MOUSELEAVE:     return "MOUSELEAVE";
    case WM_CAPTURECHANGED: return "CAPTURECHANGED";
    case WM_CANCELMODE:     return "CANCELMODE";
    case WM_ACTIVATE:       return "ACTIVATE";
    case WM_ACTIVATEAPP:    return "ACTIVATEAPP";
    case WM_KILLFOCUS:      return "KILLFOCUS";
    case WM_SETFOCUS:       return "SETFOCUS";
    case WM_SIZE:           return "SIZE";
    case WM_LBUTTONDOWN:    return "LBUTTONDOWN";
    case WM_LBUTTONUP:      return "LBUTTONUP";
    default:                return nullptr;
    }
}

// The press landed on a target that got no mouse for it, with another window in front of the game's. Measured in a loaded world:
// seven posted clicks with the game in front all held the mouse and worked, two with another window in front held none and did
// nothing, one of them on the game's own button. A click of a player always has the game in front.
bool NoMouseWithoutFront() { return g_t.landed.pressed == 1 && g_t.landed.capture == 0 && g_t.frontLanded == 0; }

// What the target read at the two moments and which window was in front, for the line of every click.
std::string Readings() {
    char text[256];
    std::snprintf(text, sizeof(text), "at the landing hovered=%d pressed=%d capture=%d front=%d; at the release (%s, %llu ms after the "
                  "press) hovered=%d pressed=%d capture=%d front=%d", g_t.landed.hovered, g_t.landed.pressed, g_t.landed.capture,
                  g_t.frontLanded, g_t.upSeen ? "seen" : "NOT seen",
                  static_cast<unsigned long long>(g_t.upSeen ? g_t.upMs - g_t.downMs : 0), g_t.atUp.hovered, g_t.atUp.pressed,
                  g_t.atUp.capture, g_t.front ? 1 : 0);
    return text;
}

// Every message of the game window while a drill holds the pointer, before the game sees it.
void OnMessage(unsigned msg, uintptr_t wParam, intptr_t lParam) {
    const bool button = msg == WM_LBUTTONDOWN || msg == WM_LBUTTONUP;
    const bool ours = (button || msg == WM_MOUSEMOVE) && (wParam & ui::native_pointer::kInjected) != 0;
    if (g_t.upSeen) return;
    if (!g_t.downSeen) {
        if (ours && msg == WM_LBUTTONDOWN) {
            g_t.downSeen = true;
            g_t.downMs = ::GetTickCount64();
        }
        return;
    }
    if (ours && msg == WM_LBUTTONUP) {
        g_t.upSeen = true;
        g_t.upMs = ::GetTickCount64();
        g_t.atUp = Read();
        g_t.front = InFront();
        g_t.cursorRead = coop::dev::drill_cursor::RealPosition(g_t.cursorX, g_t.cursorY);
        LASTINPUTINFO li{sizeof(LASTINPUTINFO), 0};
        if (::GetLastInputInfo(&li)) g_t.inputAgeMs = ::GetTickCount() - li.dwTime;
        UE_LOGI("click_trace: a click: %s", Readings().c_str());
        return;
    }
    if (ours) return;
    if (msg == WM_MOUSEMOVE) {
        ++g_t.moves;
        return;
    }
    if (!NameOf(msg)) return;
    if (g_t.events < kMaxEvents) g_t.event[g_t.events] = {msg, wParam, lParam, ::GetTickCount64() - g_t.downMs};
    ++g_t.events;
}

// How the target lost the click before the release, null when it did not or cannot be judged. Judged only for a target that was
// read as pressed: one with no press state to read holds no mouse either.
const char* Lost() {
    if (!g_t.hasTarget) return nullptr;
    if (!g_t.downSeen) return "the posted press never reached the game window's procedure";
    if (!g_t.upSeen) return "the posted release never reached the game window's procedure";
    if (g_t.landed.pressed != 1) return nullptr;
    if (NoMouseWithoutFront()) return "the game window was not in front, so the game gave the button no mouse";
    if (g_t.atUp.pressed == 0) return "the target took the press and had let go of it before the release arrived";
    if (g_t.atUp.capture == 0) return "the target took the press and had lost the mouse before the release arrived";
    if (g_t.atUp.hovered == 0) return "the target took the press and was no longer hovered when the release arrived";
    return nullptr;
}

// Something no code of the game or the mod does took the click: another window in front at the landing, or, between the press and
// the release, a hand's own button or the system taking the window's turn. A hand's mouse move, the cursor leaving the window, a
// lone WM_ACTIVATEAPP and the window's lost capture are no such signs: put between the two on purpose (drill_disturb_click), at
// the main menu, none of them loses a click. The line still tells them.
bool FromOutside() {
    if (!g_t.downSeen || !g_t.upSeen || NoMouseWithoutFront()) return true;
    for (int i = 0; i < g_t.events && i < kMaxEvents; ++i) {
        const Event& e = g_t.event[i];
        switch (e.msg) {
        case WM_CANCELMODE:
        case WM_LBUTTONDOWN:
        case WM_LBUTTONUP:
            return true;
        case WM_ACTIVATE:
            if (LOWORD(e.wParam) == WA_INACTIVE) return true;
            break;
        default:
            break;
        }
    }
    return false;
}

}  // namespace

void Begin(void* widget) {
    g_t = Trace();
    g_t.hasTarget = widget != nullptr;
    g_t.target.Set(widget);
    ui::native_pointer::SetWatcher(&OnMessage);
}

void Landed() {
    g_t.landed = Read();
    g_t.frontLanded = InFront() ? 1 : 0;
}

const char* Tell(bool effectMissing) {
    const char* lost = Lost();
    const char* const outside = lost && FromOutside() ? lost : nullptr;
    if (g_t.told || (!lost && !effectMissing)) return outside;
    g_t.told = true;
    std::string between;
    for (int i = 0; i < g_t.events && i < kMaxEvents; ++i) {
        char one[96];
        std::snprintf(one, sizeof(one), " %s(%llx,%llx)@%llums", NameOf(g_t.event[i].msg),
                      static_cast<unsigned long long>(g_t.event[i].wParam), static_cast<unsigned long long>(g_t.event[i].lParam),
                      static_cast<unsigned long long>(g_t.event[i].ms));
        between += one;
    }
    UE_LOGW("click_trace: %s: %s; between them a hand's moves %d, other messages %d%s; real cursor %s(%ld,%ld), last touch by a person %lld ms before (-1 = not readable), game window %p; from outside "
            "the game: %s",
            lost ? lost : "a click had no effect, and its target was not seen to lose it",
            Readings().c_str(), g_t.moves, g_t.events, between.c_str(), g_t.cursorRead ? "" : "unread ",
            g_t.cursorX, g_t.cursorY, g_t.inputAgeMs, static_cast<void*>(coop::dev::game_window::GameWindow()), !g_t.downSeen || !g_t.upSeen ? "a message never came" : FromOutside() ? "yes" : "nothing seen");
    return outside;
}

}  // namespace coop::dev::click_trace
