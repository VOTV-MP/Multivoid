// ui/console.cpp -- see ui/console.h.

#include "ui/console.h"

#include "coop/session/join_progress.h"
#include "l10n/l10n.h"
#include "ui/scale.h"
#include "ue_wrap/core/log.h"

#include "imgui.h"

#include <atomic>
#include <cstring>
#include <deque>
#include <mutex>
#include <string>

namespace ui::console {
namespace {

namespace jp = coop::join_progress;
using ue_wrap::log::Level;

// Fixed-size ring of fixed-size lines: the logger sink writes into it on whatever thread
// logged (including hot paths), so it must NOT allocate per line. A short mutex around a
// memcpy is the whole cost (no std::string churn). 512 lines is plenty for a connect log.
struct CLine {
    Level level = Level::Info;
    char  text[200] = "";
};
constexpr int kRingCap = 512;
CLine     g_ring[kRingCap];
uint32_t  g_count = 0;          // total lines ever written; newest kRingCap are live
std::mutex g_mu;               // guards g_ring + g_count

std::atomic<bool> g_userOpen{false};   // user toggle (auto-show during a join is separate)
// Set by OnLog (any logging thread) + consumed by Render (render thread) -> atomic, not a
// plain bool: a bool written on one thread and read on another is a data race.
std::atomic<bool> g_scrollToBottom{true};
char g_input[256] = "";

// The logger sink. Called from ue_wrap::log::Write OUTSIDE its critical section, on the
// logging thread. Cheap + non-allocating + must not log (no recursion).
void OnLog(Level level, const char* msg) {
    std::lock_guard<std::mutex> lk(g_mu);
    CLine& l = g_ring[g_count % kRingCap];
    l.level = level;
    // The marks are for the bug report; the player reads the values.
    ue_wrap::log::StripMarks(msg, l.text, sizeof(l.text));
    ++g_count;
    g_scrollToBottom.store(true, std::memory_order_relaxed);
}

ImVec4 ColorFor(Level l) {
    switch (l) {
        case Level::Warn:  return ImVec4(0.96f, 0.80f, 0.35f, 1.0f);
        case Level::Error: return ImVec4(0.97f, 0.45f, 0.45f, 1.0f);
        default:           return ImVec4(0.78f, 0.81f, 0.85f, 1.0f);
    }
}

// Minimal LOCAL command handling. Echoes + dispatches a typed line. Networked host/client
// commands arrive with the command subsystem; for now: help, clear. Logs via UE_LOGI so the
// echo flows back through the sink into the log view (and the file log).
void RunCommand(const char* cmd) {
    while (*cmd == ' ') ++cmd;
    if (*cmd == '\0') return;
    UE_LOGI("console> %s", ue_wrap::log::Text(cmd).c_str());
    if (std::strcmp(cmd, "clear") == 0) {
        std::lock_guard<std::mutex> lk(g_mu);
        g_count = 0;
        return;
    }
    if (std::strcmp(cmd, "help") == 0) {
        UE_LOGI("console: commands -- help, clear. (host/client game commands coming soon)");
        return;
    }
    UE_LOGI("console: unknown command '%s' (try 'help')", ue_wrap::log::Text(cmd).c_str());
}

}  // namespace

void Init() { ue_wrap::log::SetSink(&OnLog); }
// Focus the command field on the first frame after the console opens (the
// same deferred focus the chat input takes). Render thread reads it.
std::atomic<bool> g_focusPending{false};

bool IsOpen() { return g_userOpen.load(std::memory_order_relaxed) || jp::Active(); }
void Open()  { g_userOpen.store(true, std::memory_order_relaxed); g_focusPending.store(true, std::memory_order_relaxed); }
void Close() { g_userOpen.store(false, std::memory_order_relaxed); }
void Toggle(){
    const bool was = g_userOpen.load(std::memory_order_relaxed);
    g_userOpen.store(!was, std::memory_order_relaxed);
    if (!was) g_focusPending.store(true, std::memory_order_relaxed);
}

void Render() {
    if (!IsOpen()) return;

    const ImGuiIO& io = ImGui::GetIO();
    using ui::scale::S;
    // Bottom-anchored panel, wide + short, semi-transparent -- a Quake-style drop console.
    const float w = io.DisplaySize.x * 0.56f;
    const float h = S(260.0f);
    ImGui::SetNextWindowPos(ImVec2(S(16.0f), io.DisplaySize.y - h - S(16.0f)), ImGuiCond_Appearing);
    ImGui::SetNextWindowSize(ImVec2(w, h), ImGuiCond_Appearing);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.03f, 0.04f, 0.06f, 0.88f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, S(6.0f));

    const ImGuiWindowFlags flags = ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoCollapse;
    if (ImGui::Begin(l10n::Label(l10n::T("Console"), "coop_console"), nullptr, flags)) {
        // Log scroll region (reserve a line for the input box).
        const float inputH = ImGui::GetFrameHeightWithSpacing();
        if (ImGui::BeginChild("##log", ImVec2(0.0f, -inputH), false,
                              ImGuiWindowFlags_HorizontalScrollbar)) {
            // Snapshot the live lines under the lock, then render without it (so the sink
            // never blocks on ImGui). Copy is bounded (<= kRingCap short lines).
            static CLine snap[kRingCap];
            int n = 0;
            uint32_t startIdx = 0;
            {
                std::lock_guard<std::mutex> lk(g_mu);
                const uint32_t total = g_count;
                const uint32_t live = total < static_cast<uint32_t>(kRingCap)
                                          ? total : static_cast<uint32_t>(kRingCap);
                startIdx = total - live;
                for (uint32_t i = 0; i < live; ++i) snap[n++] = g_ring[(startIdx + i) % kRingCap];
            }
            ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(S(4.0f), S(1.0f)));
            for (int i = 0; i < n; ++i) {
                ImGui::PushStyleColor(ImGuiCol_Text, ColorFor(snap[i].level));
                ImGui::TextUnformatted(snap[i].text);
                ImGui::PopStyleColor();
            }
            ImGui::PopStyleVar();
            if (g_scrollToBottom.load(std::memory_order_relaxed) &&
                ImGui::GetScrollY() >= ImGui::GetScrollMaxY() - 4.0f) {
                ImGui::SetScrollHereY(1.0f);
            }
            g_scrollToBottom.store(false, std::memory_order_relaxed);
        }
        ImGui::EndChild();

        // Command input, shaped like the chat input: deferred focus-on-open +
        // Up/Down history recall.
        ImGui::SetNextItemWidth(-1.0f);
        if (g_focusPending.exchange(false, std::memory_order_relaxed))
            ImGui::SetKeyboardFocusHere();
        static std::deque<std::string> sHistory;   // render thread only
        static int sHistPos = -1;                  // -1 = live (not browsing)
        static std::string sLiveStash;
        struct Hist {
            static int Cb(ImGuiInputTextCallbackData* d) {
                if (d->EventFlag != ImGuiInputTextFlags_CallbackHistory || sHistory.empty()) return 0;
                const int last = static_cast<int>(sHistory.size()) - 1;
                if (d->EventKey == ImGuiKey_UpArrow) {
                    if (sHistPos < 0) { sLiveStash = d->Buf; sHistPos = last; }
                    else if (sHistPos > 0) --sHistPos;
                } else if (d->EventKey == ImGuiKey_DownArrow) {
                    if (sHistPos < 0) return 0;
                    if (sHistPos < last) ++sHistPos;
                    else {
                        d->DeleteChars(0, d->BufTextLen);
                        d->InsertChars(0, sLiveStash.c_str());
                        sHistPos = -1;
                        return 0;
                    }
                } else return 0;
                d->DeleteChars(0, d->BufTextLen);
                d->InsertChars(0, sHistory[static_cast<size_t>(sHistPos)].c_str());
                return 0;
            }
        };
        if (ImGui::InputTextWithHint("##cmd", l10n::T("type a command -- 'help'"), g_input,
                                     sizeof(g_input),
                                     ImGuiInputTextFlags_EnterReturnsTrue |
                                     ImGuiInputTextFlags_CallbackHistory, &Hist::Cb)) {
            if (g_input[0] != '\0' && (sHistory.empty() || sHistory.back() != g_input)) {
                sHistory.emplace_back(g_input);
                while (sHistory.size() > 16) sHistory.pop_front();
            }
            sHistPos = -1;
            RunCommand(g_input);
            g_input[0] = '\0';
            ImGui::SetKeyboardFocusHere(-1);  // keep focus for the next command
        }
    }
    ImGui::End();

    ImGui::PopStyleVar();
    ImGui::PopStyleColor();
}

}  // namespace ui::console
