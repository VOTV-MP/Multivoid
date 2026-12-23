// coop/voice/voice_keys.cpp -- see coop/voice/voice_keys.h.

#include "coop/voice/voice_keys.h"

#include "coop/input/input_owner.h"
#include "coop/input/key_message.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"

#include <windows.h>

#include <atomic>

namespace coop::voice_keys {
namespace {

constexpr int kKeys = 4;

struct State {
    std::atomic<int>      vk{0};
    std::atomic<uint32_t> press{0};     // moves at every press and release: the judgement of an older press is dropped
    std::atomic<bool>     held{false};
    std::atomic<uint32_t> taken{0}, refused{0};
};
State             g_state[kKeys];
std::atomic<bool> g_drillKeys{false};
bool              g_refusalSaid = false;   // game thread: a taken press clears it
void (*g_muteToggle)() = nullptr;          // game thread

State& Of(Key k) { return g_state[static_cast<int>(k)]; }

// The key is let go of; the number of this newer state.
uint32_t Drop(State& s) {
    s.held.store(false);
    return s.press.fetch_add(1) + 1;
}

// Game thread: the one question a press is asked.
void Judge(Key k, int vk, uint32_t press) {
    State& s = Of(k);
    const bool current = s.press.load() == press;   // neither released nor pressed again since
    if (!current && k != Key::Mute) return;         // the mute key acts on its press, however short the tap
    if (coop::input::input_owner::TextFieldTakes(static_cast<unsigned>(vk))) {
        s.refused.fetch_add(1);
        if (!g_refusalSaid) UE_LOGI("voice: key 0x%X is typed into a text field: not taken", vk);   // not per letter
        g_refusalSaid = true;
        return;
    }
    g_refusalSaid = false;
    if (current) s.held.store(true);
    if (k == Key::Mute && g_muteToggle) g_muteToggle();
    s.taken.fetch_add(1);
}

}  // namespace

void SetKeys(int talk, int whisper, int radio, int mute) {
    const int vks[kKeys] = {talk, whisper, radio, mute};
    bool changed = false;
    for (int i = 0; i < kKeys; ++i) changed = changed || g_state[i].vk.load() != vks[i];
    if (!changed) return;
    for (int i = 0; i < kKeys; ++i) {
        g_state[i].vk.store(vks[i]);
        Drop(g_state[i]);
    }
}

void SetMuteToggle(void (*toggle)()) { g_muteToggle = toggle; }

void OnWindowMessage(unsigned msg, uintptr_t wParam, intptr_t lParam) {
    if (msg == WM_KILLFOCUS) {   // the release of a held key goes to another window
        for (State& s : g_state) Drop(s);
        return;
    }
    const coop::input::key_message::Edge edge = coop::input::key_message::EdgeOf(msg, wParam, lParam);
    if (edge.vk == 0) return;
    // One key may serve several functions: each is judged.
    for (int i = 0; i < kKeys; ++i) {
        if (!coop::input::key_message::Names(g_state[i].vk.load(), edge.vk)) continue;
        const uint32_t press = Drop(g_state[i]);
        if (!edge.down) continue;
        ue_wrap::game_thread::Post([k = static_cast<Key>(i), vk = edge.vk, press] { Judge(k, vk, press); });
    }
}

bool Held(Key k) {
    const State& s = Of(k);
    if (!s.held.load()) return false;
    // A release can go to another window: the key must be physically down too, so a lost release never leaves the
    // microphone open.
    return g_drillKeys.load() || (::GetAsyncKeyState(s.vk.load()) & 0x8000) != 0;
}

void SetDrillKeys(bool on) { g_drillKeys.store(on); }

Seen SeenOf(Key k) {
    const State& s = Of(k);
    return {s.taken.load(), s.refused.load()};
}

}  // namespace coop::voice_keys
