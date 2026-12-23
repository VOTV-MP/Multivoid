// ui/ping_key.cpp -- see ui/ping_key.h.

#include "ui/ping_key.h"

#include "coop/comms/chat_sync.h"
#include "coop/comms/ping.h"
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/input/input_owner.h"
#include "coop/input/key_message.h"
#include "ui/overlay_hotkeys.h"

#include "ue_wrap/core/log.h"

#include <cstring>

namespace ui::ping_key {
namespace {

// The ping's key when this message is its press and a session runs (no line is said without one), else 0.
int OwnPress(unsigned msg, uintptr_t wParam, intptr_t lParam) {
    const coop::input::key_message::Edge edge = coop::input::key_message::EdgeOf(msg, wParam, lParam);
    if (!edge.down || edge.vk == 0 || edge.vk != coop::ping::KeyVk() || !coop::chat_sync::SessionActive()) return 0;
    return edge.vk;
}

Presses g_seen;

const char* g_said = nullptr;  // the reason of the last refusal's line; a press that asks clears it

// Counted, and said when the reason changes: a letter as the key is typed in the chat over and over. `how` stands before
// the words in the line alone.
void Refuse(const char* why, const char* how = "") {
    ++g_seen.refused;
    g_seen.why = why;
    if (g_said && std::strcmp(g_said, why) == 0) return;
    g_said = why;
    UE_LOGI("ping: key refused: %s%s", how, why);
}

// What keeps a press from pinging, or null. A surface of the game's holds modifiers and F keys too, so it is asked whole;
// the rest are the chat key's gates.
const char* Gate(int vk, ChatGate chatGate) {
    static const bool s_off = coop::config::ResolveFlag(coop::config_registry::rows::ping_gate_off);  // [dev] red
    if (s_off) return nullptr;
    if (coop::input::input_owner::InterfaceOwnsInput()) return "a game interface holds input";
    return chatGate(static_cast<unsigned>(vk), false);
}

}  // namespace


void OnWindowMessage(unsigned msg, uintptr_t wParam, intptr_t lParam, ChatGate chatGate) {
    const int vk = OwnPress(msg, wParam, lParam);
    if (vk == 0) return;
    // A key two things hold is the other one's: the voice keys are asked before the ping.
    const auto held = ui::overlay_hotkeys::FunctionOnKey(static_cast<uint16_t>(vk), 0);
    if (held != ui::overlay_hotkeys::Function::Ping) return Refuse(ui::overlay_hotkeys::Name(held), "held by ");
    if (const char* why = Gate(vk, chatGate)) return Refuse(why);
    ++g_seen.asked;
    g_said = nullptr;
    coop::ping::Ask();
}

void OnKeyTaken(unsigned msg, uintptr_t wParam, intptr_t lParam, const char* holder) {
    if (OwnPress(msg, wParam, lParam) != 0) Refuse(holder, "held by ");
}

Presses Seen() { return g_seen; }

}  // namespace ui::ping_key
