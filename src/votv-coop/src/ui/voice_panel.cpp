// ui/voice_panel.cpp -- see ui/voice_panel.h.

#include "ui/voice_panel.h"

#include "coop/voice/voice_capture.h"
#include "coop/voice/voice_chat.h"
#include "coop/voice/voice_playback.h"
#include "coop/config/config.h"
#include "coop/player/roster.h"
#include "l10n/l10n.h"
#include "l10n/mark.h"
#include "ui/overlay_hotkeys.h"
#include "ui/scale.h"
#include "ui/voice_icons.h"
#include "ui/voice_panel_players.h"

#include "imgui.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace ui::voice_panel {
namespace {

namespace VC = coop::voice_chat;

// Atomic because the panel's open flag is written and read from three threads: Toggle runs on
// the game-window WndProc thread (the V key); Close is reached from there, from the render thread's
// re-fault guard, and from the game thread at session teardown; IsOpen and Render are read on the
// WndProc and render threads both.
std::atomic<bool> g_open{false};

// Device lists are enumerated once per panel-open (and on Rescan), never per frame:
// ma_context_init walks the audio stack. The PTT key label is cached the same way, since
// ReadIniValue is a file read.
bool g_devicesFresh = false;
std::vector<std::string> g_micDevices;
std::vector<std::string> g_outDevices;
char g_micCurrent[160] = {};
char g_outCurrent[160] = {};
char g_pttKey[32] = {};
char g_radioKey[32] = {};

// The radio key's capture. Its button arms it; the next key pressed down that was not already down when it armed is the key (the click
// that armed it is a mouse button, never a key here); Escape cancels. A key Multivoid itself takes (the menu, the chat, push-to-talk,
// whisper, mute) is refused with a note. Render thread.
bool g_radioCapturing = false;
bool g_capDown[256] = {};
const char* g_radioNote = nullptr;

int KeyOf(const char* s) {
    if (!s || !s[0]) return 0;
    if (!s[1]) return (s[0] >= 'a' && s[0] <= 'z') ? s[0] - 'a' + 'A' : static_cast<unsigned char>(s[0]);
    return static_cast<int>(std::strtol(s, nullptr, 0));
}

// A key's name as the keyboard calls it, UTF-8 for ImGui.
std::string KeyName(int vk) {
    if ((vk >= 'A' && vk <= 'Z') || (vk >= '0' && vk <= '9')) return std::string(1, static_cast<char>(vk));
    if (vk == VK_XBUTTON1) return "Mouse 4";
    if (vk == VK_XBUTTON2) return "Mouse 5";
    LONG scan = static_cast<LONG>(MapVirtualKeyW(static_cast<UINT>(vk), MAPVK_VK_TO_VSC)) << 16;
    switch (vk) {
    case VK_INSERT: case VK_DELETE: case VK_HOME: case VK_END: case VK_PRIOR: case VK_NEXT:
    case VK_LEFT: case VK_RIGHT: case VK_UP: case VK_DOWN: case VK_RCONTROL: case VK_RMENU: case VK_DIVIDE:
        scan |= 1 << 24;   // the extended keys, or the name is the number pad's
        break;
    default: break;
    }
    wchar_t w[64] = {};
    char out[160] = {};
    if (scan && GetKeyNameTextW(scan, w, 64) > 0 && WideCharToMultiByte(CP_UTF8, 0, w, -1, out, sizeof(out), nullptr, nullptr) > 0)
        return out;
    char hex[16];
    std::snprintf(hex, sizeof(hex), "0x%02X", vk);
    return hex;
}

// The row's spelling of a key: a letter or digit as itself, anything else as its virtual-key number.
std::string KeyValue(int vk) {
    if ((vk >= 'A' && vk <= 'Z') || (vk >= '0' && vk <= '9')) return std::string(1, static_cast<char>(vk));
    char hex[16];
    std::snprintf(hex, sizeof(hex), "0x%02X", vk);
    return hex;
}

// While armed, a frame's look at the keyboard: the first key newly down is the radio's.
void PollRadioCapture() {
    if (!g_radioCapturing) return;
    for (int vk = 0x05; vk < 256; ++vk) {
        if (vk == VK_SHIFT || vk == VK_CONTROL || vk == VK_MENU) continue;   // the sided keys name them
        const bool down = (GetAsyncKeyState(vk) & 0x8000) != 0;
        const bool was = g_capDown[vk];
        g_capDown[vk] = down;
        if (!down || was) continue;
        g_radioCapturing = false;
        if (vk == VK_ESCAPE) return;
        const ui::overlay_hotkeys::Function taken = ui::overlay_hotkeys::FunctionOnKey(static_cast<uint16_t>(vk), 0);
        if (taken != ui::overlay_hotkeys::Function::None && taken != ui::overlay_hotkeys::Function::Radio) {
            g_radioNote = L10N_MARK("That key is one Multivoid already uses.");
            return;
        }
        g_radioNote = nullptr;
        const std::string value = KeyValue(vk);
        coop::config::SetValue(coop::config_registry::rows::voice_radio_ptt_key, value.c_str());
        std::snprintf(g_radioKey, sizeof(g_radioKey), "%s", value.c_str());
        return;
    }
}

// Each slider's handle value -- stored on every frame the handle is held, and on the frame a
// typed value (Ctrl+click, Enter) applies, when the item is already inactive -- and whether an
// edit is open (a drag, or a typed value not yet committed). Written by Render and read by the
// release branch and by CommitAbandonedDrag, all on the render thread; Close(), which runs on
// three threads, never touches them. The release branch commits the handle's own value from
// these, and an edit the panel's closing abandons is committed from these.
std::atomic<float> g_pendingThreshold{0.0f};
std::atomic<float> g_pendingGain{0.0f};
std::atomic<float> g_pendingVolume{0.0f};
std::atomic<bool>  g_draggingThreshold{false};
std::atomic<bool>  g_draggingGain{false};
std::atomic<bool>  g_draggingVolume{false};

// The one path from a slider to its row: the release branch and CommitAbandonedDrag. fmt is the
// slider's own format, so the row holds what the handle showed.
void CommitSlider(const coop::config_registry::FloatRow& row, float v, const char* fmt) {
    char text[16];
    std::snprintf(text, sizeof(text), fmt, v);
    coop::config::SetValue(row, text);
}

void RefreshDevices() {
    g_micDevices = coop::voice::Capture::EnumerateDevices();
    g_outDevices = coop::voice::Playback::EnumerateDevices();
    std::snprintf(g_micCurrent, sizeof(g_micCurrent), "%s",
                  coop::config::ResolveString(coop::config_registry::rows::voice_mic_device).c_str());
    std::snprintf(g_outCurrent, sizeof(g_outCurrent), "%s",
                  coop::config::ResolveString(coop::config_registry::rows::voice_output_device).c_str());
    std::snprintf(g_pttKey, sizeof(g_pttKey), "%s",
                  coop::config::ResolveString(coop::config_registry::rows::voice_ptt_key).c_str());
    std::snprintf(g_radioKey, sizeof(g_radioKey), "%s",
                  coop::config::ResolveString(coop::config_registry::rows::voice_radio_ptt_key).c_str());
    g_radioCapturing = false;   // a panel that opens again is not waiting for a key; the render thread's, as Toggle and Close are not
    g_radioNote = nullptr;
    g_devicesFresh = true;
}

// A device combo: "(system default)" + the enumerated names. Sets the row on selection; the row's
// subscriber reopens the devices.
void DeviceCombo(const char* text, const char* id, const coop::config_registry::StringRow& row,
                 char* current, size_t currentCap, const std::vector<std::string>& names) {
    const char* shown = current[0] ? current : l10n::T("(system default)");
    if (ImGui::BeginCombo(l10n::Label(text, id), shown)) {
        if (ImGui::Selectable(l10n::Label(l10n::T("(system default)"), "system_default"), !current[0])) {
            current[0] = 0;
            coop::config::SetValue(row, "");
        }
        for (const std::string& n : names) {
            const bool sel = n == current;
            if (ImGui::Selectable(n.c_str(), sel)) {
                std::snprintf(current, currentCap, "%s", n.c_str());
                coop::config::SetValue(row, n.c_str());
            }
        }
        ImGui::EndCombo();
    }
}

}  // namespace

void Toggle() {
    g_open = !g_open;
    if (g_open) g_devicesFresh = false;  // re-enumerate on each open
}

void Close() { g_open = false; }

bool IsOpen() { return g_open; }

void CommitAbandonedDrag() {
    if (g_open.load(std::memory_order_relaxed)) return;
    if (g_draggingThreshold.exchange(false))
        CommitSlider(::coop::config_registry::rows::voice_threshold_db, g_pendingThreshold.load(),
                     "%.0f");
    if (g_draggingGain.exchange(false))
        CommitSlider(::coop::config_registry::rows::voice_mic_gain_db, g_pendingGain.load(), "%.0f");
    if (g_draggingVolume.exchange(false))
        CommitSlider(::coop::config_registry::rows::voice_volume, g_pendingVolume.load(), "%.2f");
}

void Render() {
    if (!g_open.load(std::memory_order_relaxed)) return;
    if (!g_devicesFresh) RefreshDevices();

    VC::UiSnapshot s;
    VC::GetUiSnapshot(s);

    const ImGuiIO& io = ImGui::GetIO();
    using ui::scale::S;
    ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.45f),
                            ImGuiCond_FirstUseEver, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(S(760.0f), 0.0f), ImGuiCond_Always);
    // Begin's close-X needs a plain bool*, so the atomic is bridged through a local and written
    // back by a destructor rather than at each exit. Written back by hand, it has to be repeated on
    // every path out of this function, and the one path that forgets it is invisible: with voice
    // enabled -- the normal case, and the only one a player ever sees -- the X cleared the local,
    // nothing consumed it, g_open stayed true, and the next frame reopened the window with a fresh
    // open=true. V kept working throughout, because V drives g_open directly. A destructor cannot
    // be forgotten by a branch someone adds later.
    bool open = true;
    struct CloseOnX {
        const bool& open;
        ~CloseOnX() {
            if (!open) g_open.store(false, std::memory_order_relaxed);
        }
    } closeOnX{open};
    if (ImGui::Begin(l10n::Label(l10n::T("Voice chat"), "coop_voice_panel"), &open,
                     ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_AlwaysAutoResize |
                         ImGuiWindowFlags_NoSavedSettings)) {
        if (!s.enabled) {
            char off[512];
            l10n::Fmt(off, sizeof(off),
                      l10n::T("Voice chat is turned off (%s=0 in multivoid.ini). "
                              "Set it to 1 and restart the game to use voice."),
                      "voice.enabled");
            ImGui::TextWrapped("%s", off);
            ImGui::End();
            return;  // closeOnX writes the X back on the way out
        }
        // Two columns: the settings, then every other player's volume (voice_panel_players). The column is the table's, so each stays its width.
        if (!ImGui::BeginTable("##voicepanel", 2, ImGuiTableFlags_SizingFixedFit)) {
            ImGui::End();
            return;
        }
        ImGui::TableSetupColumn("##settings", ImGuiTableColumnFlags_WidthFixed, S(370.0f));
        ImGui::TableSetupColumn("##players", ImGuiTableColumnFlags_WidthFixed, S(370.0f));
        ImGui::TableNextRow();
        ImGui::TableSetColumnIndex(0);
        if (!s.captureOk)
            ImGui::TextColored(ImVec4(1.0f, 0.7f, 0.3f, 1.0f), "%s",
                               l10n::T("No microphone -- voice is receive-only."));
        if (!s.playbackOk)
            ImGui::TextColored(ImVec4(1.0f, 0.5f, 0.4f, 1.0f), "%s",
                               l10n::T("No output device -- you can't hear voice."));

        // Mic meter row: live level bar + the local state icon.
        {
            const float frac = std::clamp((s.micLevelDb + 60.0f) / 60.0f, 0.0f, 1.0f);
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted(l10n::T("Mic"));
            ImGui::SameLine(S(60.0f));
            const ImVec4 barCol = s.transmitting ? ImVec4(0.30f, 0.80f, 0.40f, 1.0f)
                                                 : ImVec4(0.45f, 0.50f, 0.56f, 1.0f);
            ImGui::PushStyleColor(ImGuiCol_PlotHistogram, barCol);
            char db[24];
            std::snprintf(db, sizeof(db), "%.0f dB", s.micLevelDb);
            ImGui::ProgressBar(frac, ImVec2(-S(34.0f), 0.0f), db);
            ImGui::PopStyleColor();
            ImGui::SameLine();
            const ImVec2 p = ImGui::GetCursorScreenPos();
            ui::voice_icons::Draw(ImGui::GetWindowDrawList(),
                                  ImVec2(p.x + S(9.0f), p.y + ImGui::GetTextLineHeight() * 0.6f),
                                  S(16.0f), static_cast<VC::VoiceIcon>(s.localIcon), 1.0f);
            ImGui::Dummy(ImVec2(S(20.0f), ImGui::GetTextLineHeight()));
        }

        bool muted = s.muted != 0;
        if (ImGui::Checkbox(l10n::Label(l10n::T("Mute my microphone"), "mute_my_microphone"), &muted))
            VC::SetMuted(muted);

        ImGui::Spacing();
        ImGui::SeparatorText(l10n::Label(l10n::T("Activation"), "activation"));
        int mode = s.activationMode ? 1 : 0;
        char pttLabel[256];
        l10n::Fmt(pttLabel, sizeof(pttLabel), l10n::T("Push-to-talk (key: %s)"), g_pttKey);
        if (ImGui::RadioButton(l10n::Label(pttLabel, "push_to_talk"), &mode, 0))
            coop::config::SetValue(::coop::config_registry::rows::voice_mode, "ptt");
        ImGui::SameLine();
        ImGui::TextDisabled("(?)");
        if (ImGui::IsItemHovered()) {
            char tip[512];
            l10n::Fmt(tip, sizeof(tip),
                      l10n::T("Hold the key to talk. Change the key via %s\n"
                              "in multivoid.ini (single letter or a virtual-key number)."),
                      "voice.ptt_key");
            ImGui::SetTooltip("%s", tip);
        }
        if (ImGui::RadioButton(l10n::Label(l10n::T("Voice activation"), "voice_activation"), &mode, 1))
            coop::config::SetValue(::coop::config_registry::rows::voice_mode, "activation");
        // The radio key: every player hears it, at any distance, over static; nobody hears it while an event runs. Its button takes the
        // next key pressed; Off clears it.
        ImGui::Spacing();
        ImGui::SeparatorText(l10n::Label(l10n::T("Radio"), "radio"));
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(l10n::T("Radio push-to-talk"));
        ImGui::SameLine();
        const int radioVk = KeyOf(g_radioKey);
        const std::string radioName = g_radioCapturing ? std::string(l10n::T("Press a key (Esc cancels)"))
                                      : radioVk ? KeyName(radioVk) : std::string(l10n::T("off"));
        if (ImGui::Button(l10n::Label(radioName.c_str(), "radio_key")) && !g_radioCapturing) {
            g_radioCapturing = true;
            g_radioNote = nullptr;
            for (int vk = 0; vk < 256; ++vk) g_capDown[vk] = (GetAsyncKeyState(vk) & 0x8000) != 0;
        }
        ImGui::SameLine();
        if (ImGui::Button(l10n::Label(l10n::T("Off"), "radio_key_off"))) {
            g_radioCapturing = false;
            g_radioNote = nullptr;
            g_radioKey[0] = 0;
            coop::config::SetValue(coop::config_registry::rows::voice_radio_ptt_key, "");
        }
        ImGui::SameLine();
        ImGui::TextDisabled("(?)");
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("%s", l10n::T("Hold the key to talk to every player at once, at any distance, over static.\n"
                                            "While the host's game runs an event the radio is jammed: nobody hears it."));
        PollRadioCapture();
        if (g_radioNote) ImGui::TextDisabled("%s", l10n::T(g_radioNote));
        // The three sliders: the drag previews live through the voice_chat setters, and the
        // release commits the row (CommitSlider), whose subscriber is the apply. The pending atomic
        // holds the handle's value from every active frame and from the frame a typed value is
        // applied (SliderFloat returns true then, the item already inactive), never the frame's
        // snapshot float. The ranges are the panel's own, narrower than the rows'; AlwaysClamp
        // holds a typed value (Ctrl+click) to them.
        // MTA keeps the in-memory setting as the live value, saved on OK and reverted on Cancel
        // (CSettings.cpp:5568-5575, :3888-3889, :3904-3916).
        // Source's cvarslider has no live preview and writes the cvar at drag end or on the
        // dialog's OK, discarding on Close (cvarslider.cpp:310-333, tf_controls.cpp:746-755).
        // Ours previews live because SetValue writes the ini, logs `config: SET` and notifies on
        // every set (config_runtime.cpp), so the row cannot be MTA's per-frame in-memory store;
        // the row is set once, on release, and a drag the panel's closing abandons is committed
        // rather than reverted because this panel has no OK/Cancel and every other control
        // applies at once.
        if (mode == 1) {
            float thr = s.thresholdDb;
            if (ImGui::SliderFloat(l10n::Label(l10n::T("Threshold"), "threshold"), &thr, -100.0f, 0.0f,
                                   "%.0f dB", ImGuiSliderFlags_AlwaysClamp)) {
                VC::SetThresholdDb(thr);
                g_pendingThreshold.store(thr);
            }
            if (ImGui::IsItemActive()) {
                g_pendingThreshold.store(thr);
                g_draggingThreshold.store(true);
            }
            if (ImGui::IsItemDeactivatedAfterEdit()) {
                g_draggingThreshold.exchange(false);
                CommitSlider(::coop::config_registry::rows::voice_threshold_db,
                             g_pendingThreshold.load(), "%.0f");
            } else if (ImGui::IsItemDeactivated()) {
                g_draggingThreshold.exchange(false);
            }
            ImGui::SameLine();
            ImGui::TextDisabled("(?)");
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("%s", l10n::T("Speech louder than this transmits. Watch the mic\n"
                                                "meter: set the slider just above your room's noise."));
            // 0 dB is full scale, so nothing would ever transmit: warn rather than let the panel
            // sit there silently never activating.
            if (thr > -5.0f)
                ImGui::TextColored(ImVec4(1.0f, 0.7f, 0.3f, 1.0f), "%s",
                                   l10n::T("Threshold near 0 dB -- the mic will almost never "
                                           "trigger. Try -50 dB."));
        }

        ImGui::Spacing();
        ImGui::SeparatorText(l10n::Label(l10n::T("Levels"), "levels"));
        float gain = s.gainDb;
        if (ImGui::SliderFloat(l10n::Label(l10n::T("Mic gain"), "mic_gain"), &gain, -40.0f, 24.0f,
                               "%+.0f dB", ImGuiSliderFlags_AlwaysClamp)) {
            VC::SetGainDb(gain);
            g_pendingGain.store(gain);
        }
        if (ImGui::IsItemActive()) {
            g_pendingGain.store(gain);
            g_draggingGain.store(true);
        }
        if (ImGui::IsItemDeactivatedAfterEdit()) {
            g_draggingGain.exchange(false);
            CommitSlider(::coop::config_registry::rows::voice_mic_gain_db, g_pendingGain.load(),
                         "%.0f");
        } else if (ImGui::IsItemDeactivated()) {
            g_draggingGain.exchange(false);
        }
        float vol = s.masterVolume;
        if (ImGui::SliderFloat(l10n::Label(l10n::T("Voice volume"), "voice_volume"), &vol, 0.0f, 3.0f,
                               "%.2fx", ImGuiSliderFlags_AlwaysClamp)) {
            VC::SetMasterVolume(vol);
            g_pendingVolume.store(vol);
        }
        if (ImGui::IsItemActive()) {
            g_pendingVolume.store(vol);
            g_draggingVolume.store(true);
        }
        if (ImGui::IsItemDeactivatedAfterEdit()) {
            g_draggingVolume.exchange(false);
            CommitSlider(::coop::config_registry::rows::voice_volume, g_pendingVolume.load(), "%.2f");
        } else if (ImGui::IsItemDeactivated()) {
            g_draggingVolume.exchange(false);
        }
        // The range is the host's in a session; read-only here. The two roster facts are read
        // on the render thread each frame the panel draws (the roster refreshes them on a
        // throttle, so the label may lag a session's start or end by a fraction of a second).
        {
            coop::roster::Snapshot rs;
            coop::roster::GetSnapshot(rs);
            // The range as a value, then the sentence that carries it: one msgid per whose
            // range it is, so a translation orders the whole line.
            char rangeBuf[256];
            const char* range = rangeBuf;
            if (s.distanceCm > 0.0f)
                l10n::Fmt(rangeBuf, sizeof(rangeBuf), l10n::T("%.0f cm"), s.distanceCm);
            else
                range = l10n::T("unlimited");
            char line[256];
            if (!rs.inSession)
                l10n::Fmt(line, sizeof(line), l10n::T("Voice range: %s"), range);
            else if (coop::roster::LocalIsHost())
                l10n::Fmt(line, sizeof(line),
                          l10n::T("Voice range: %s (your server's; multivoid.ini until the settings page)"),
                          range);
            else
                l10n::Fmt(line, sizeof(line), l10n::T("Voice range: %s (set by the host)"), range);
            ImGui::TextDisabled("%s", line);
        }

        ImGui::Spacing();
        ImGui::SeparatorText(l10n::Label(l10n::T("Devices"), "devices"));
        DeviceCombo(l10n::T("Microphone"), "microphone", coop::config_registry::rows::voice_mic_device,
                    g_micCurrent, sizeof(g_micCurrent), g_micDevices);
        bool throughGame = s.throughGame != 0;
        if (ImGui::Checkbox(l10n::Label(l10n::T("Play voices through the game's sound"), "voices_through_game"), &throughGame))
            coop::config::SetValue(::coop::config_registry::rows::voice_through_game, throughGame ? "1" : "0");
        ImGui::SameLine();
        ImGui::TextDisabled("(?)");
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("%s", l10n::T("Mainly for the in-game video camera: with this on, the camera records\n"
                                            "other players' voices, and voices come from where each player stands.\n"
                                            "Turn it off to send voices to a separate output device instead."));
        // Shown, not removed: while the game plays the voices there is no device of ours to choose.
        ImGui::BeginDisabled(throughGame);
        DeviceCombo(l10n::T("Output"), "output", coop::config_registry::rows::voice_output_device,
                    g_outCurrent, sizeof(g_outCurrent), g_outDevices);
        ImGui::EndDisabled();
        if (throughGame) ImGui::TextDisabled("%s", l10n::T("(off while voices play through the game)"));
        if (ImGui::SmallButton(l10n::Label(l10n::T("Rescan devices"), "rescan_devices")))
            RefreshDevices();
        ImGui::SameLine();
        ImGui::TextDisabled("(?)");
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("%s", l10n::T("Device changes apply immediately (the voice engine\n"
                                            "reopens on the game's next tick)."));
        ImGui::TableSetColumnIndex(1);
        ui::voice_panel_players::Draw(s);
        ImGui::EndTable();
    }
    ImGui::End();
}

}  // namespace ui::voice_panel
