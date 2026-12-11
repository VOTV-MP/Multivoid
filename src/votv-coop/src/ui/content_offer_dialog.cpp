// ui/content_offer_dialog.cpp -- see ui/content_offer_dialog.h.

#include "ui/content_offer_dialog.h"

#include "coop/object_content/kinds/custom_picture.h"   // the ceilings the tooltip says
#include "l10n/l10n.h"
#include "ui/menu_sfx.h"
#include "ui/scale.h"

#include "imgui.h"

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <mutex>
#include <string>

namespace ui::content_offer_dialog {

using coop::content_policy::Kind;
using coop::content_policy::kKindCount;
using coop::content_policy::kKindTokens;
using coop::content_policy::offer::Entry;
using coop::content_policy::server_memory::Answer;
using ui::scale::S;

namespace {

// What the game thread hands the window: the offered kinds, the host it was armed for and the arming token of the window (the
// counter moves on at each Arm). Held behind a mutex taken for a copy only, never across a draw, so a fault inside a frame cannot leave
// it locked for the game thread.
struct Shared {
    bool        present[kKindCount] = {};
    Entry       entry[kKindCount];
    std::string hostKey;
    std::string nick;
    uint64_t    token = 0;   // the arming counter's value (Arm is given it)
};
std::mutex        g_mu;
Shared            g_shared;
std::atomic<bool> g_open{false};

// The render thread's own: the ticks and the Remember box, reset when a new Arm's token is seen.
struct Choices {
    bool     seen[kKindCount] = {};
    bool     ticked[kKindCount] = {};
    bool     remember = false;
};
Choices g_choices;

// A picture's (?) line: the ceilings the store keeps.
std::string PicturesHelp() {
    char text[320];
    const std::string most = coop::content_policy::offer::BytesText(coop::object_content::custom_picture::kMaxPictureBytes);
    l10n::Fmt(text, sizeof(text),
              l10n::T("These are the host's own files. At most %1$llu pictures are taken, each of at most %2$s; "
                      "more that arrive later follow your choice."),
              static_cast<unsigned long long>(coop::object_content::custom_picture::kMaxHeldPictures), most.c_str());
    return text;
}

// What each kind is called in the window and what its (?) says, in Kind order. A kind added to content_kind.h does not
// build until it has both, so a remembered server's window names a new kind in its own words.
struct KindText {
    const char* label;
    std::string (*help)();
};
constexpr KindText kKindText[] = {
    {L10N_MARK("Pictures (posters, rugs, flags, paintings)"), &PicturesHelp},
};
static_assert(sizeof(kKindText) / sizeof(kKindText[0]) == kKindCount, "every content kind needs its label and its (?) text");

void Help(const char* text) {
    ImGui::SameLine();
    ImGui::TextDisabled("(?)");
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", text);
}

void Put(const Entry& e) {
    const size_t i = static_cast<size_t>(e.kind);
    g_shared.entry[i] = e;
    g_shared.present[i] = true;
}

}  // namespace

void Arm(uint64_t token, const std::string& hostKey, const std::string& nick, const Entry* entries, size_t count) {
    std::lock_guard<std::mutex> lk(g_mu);
    g_shared = Shared{};
    g_shared.hostKey = hostKey;
    g_shared.nick = nick;
    g_shared.token = token;
    for (size_t i = 0; i < count; ++i) Put(entries[i]);
    g_open.store(true, std::memory_order_release);
}

void Merge(const Entry* entries, size_t count) {
    std::lock_guard<std::mutex> lk(g_mu);
    for (size_t i = 0; i < count; ++i) Put(entries[i]);
}

bool IsOpen() { return g_open.load(std::memory_order_relaxed); }

// No lock: the overlay's re-fault guard calls this after a fault inside Render, and the window's open flag is all it
// must clear.
void Clear() { g_open.store(false, std::memory_order_release); }

void Render() {
    if (!g_open.load(std::memory_order_acquire)) return;
    Shared snap;
    {
        std::lock_guard<std::mutex> lk(g_mu);
        snap = g_shared;
    }
    // A new Arm is a new window: the ticks and the Remember box start over.
    static uint64_t seenToken = 0;
    if (seenToken != snap.token) {
        seenToken = snap.token;
        g_choices = Choices{};
    }
    for (size_t i = 0; i < kKindCount; ++i) {
        if (snap.present[i] && !g_choices.seen[i]) {
            g_choices.seen[i] = true;
            g_choices.ticked[i] = true;
        }
    }

    ui::menu_sfx::FrameBegin();
    const ImGuiIO& io = ImGui::GetIO();
    ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f), ImGuiCond_Appearing,
                            ImVec2(0.5f, 0.5f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, S(8.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(S(18.0f), S(16.0f)));
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.07f, 0.09f, 0.12f, 0.98f));

    const ImGuiWindowFlags flags = ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
                                   ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_AlwaysAutoResize |
                                   ImGuiWindowFlags_NoTitleBar;
    bool answered = false;
    bool download = false;
    if (ImGui::Begin("###coop_content_offer", nullptr, flags)) {
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.55f, 0.80f, 1.0f, 1.0f));
        ImGui::TextUnformatted(l10n::T("This server has custom content"));
        ImGui::PopStyleColor();
        ImGui::Spacing();
        ImGui::Separator();
        ImGui::Spacing();

        // The nick is a stranger's text: drawn raw, so a `%` or `##` in it means nothing.
        ImGui::TextUnformatted(l10n::T("Server:"));
        ImGui::SameLine();
        ImGui::TextUnformatted(snap.nick.c_str());
        {
            char tip[320];
            const std::string first8 = snap.hostKey.size() >= 12 ? snap.hostKey.substr(4, 8) : std::string();
            if (first8.empty())
                std::snprintf(tip, sizeof(tip), "%s",
                              l10n::T("This server's identity is not known, so an answer cannot be remembered."));
            else
                l10n::Fmt(tip, sizeof(tip),
                          l10n::T("A name can be claimed by anyone. This server's key starts with %1$s, and no other "
                                  "server can present it."),
                          first8.c_str());
            Help(tip);
        }
        ImGui::Spacing();
        ImGui::PushTextWrapPos(S(460.0f));
        ImGui::TextWrapped("%s", l10n::T("Nothing is downloaded until you choose. These are the server's own files."));
        ImGui::PopTextWrapPos();
        ImGui::Spacing();

        for (size_t i = 0; i < kKindCount; ++i) {
            if (!snap.present[i]) continue;
            char line[200];
            const std::string size = coop::content_policy::offer::BytesText(snap.entry[i].tally.bytes);
            l10n::Fmt(line, sizeof(line),
                      l10n::Tn("%1$s -- %2$llu file, %3$s", "%1$s -- %2$llu files, %3$s", snap.entry[i].tally.count),
                      l10n::T(kKindText[static_cast<size_t>(snap.entry[i].kind)].label), static_cast<unsigned long long>(snap.entry[i].tally.count),
                      size.c_str());
            const std::string label = std::string(line) + "###offer_" + kKindTokens[i];
            ImGui::Checkbox(label.c_str(), &g_choices.ticked[i]);
            Help(kKindText[static_cast<size_t>(snap.entry[i].kind)].help().c_str());
        }
        ImGui::Spacing();
        ImGui::Checkbox(l10n::Label(l10n::T("Remember for this server"), "coop_offer_remember"), &g_choices.remember);
        Help(l10n::T("Kept in content_servers.txt in the game folder, under this server's key. Change it any time in "
                     "Settings > Custom content."));
        ImGui::Spacing();
        ImGui::Spacing();

        const float bw = S(170.0f);
        const float gap = S(12.0f);
        ImGui::SetCursorPosX((ImGui::GetWindowWidth() - 2.0f * bw - gap) * 0.5f);
        if (ui::menu_sfx::Button(l10n::Label(l10n::T("Download"), "coop_offer_download"), ImVec2(bw, S(30.0f)))) {
            answered = true;
            download = true;
        }
        ImGui::SameLine(0.0f, gap);
        if (ui::menu_sfx::Button(l10n::Label(l10n::T("Not now"), "coop_offer_not_now"), ImVec2(bw, S(30.0f))))
            answered = true;
    }
    ImGui::End();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(2);
    ui::menu_sfx::FrameEnd();

    if (answered) {
        Answer choices[kKindCount] = {};
        for (size_t i = 0; i < kKindCount; ++i)
            if (snap.present[i]) choices[i] = (download && g_choices.ticked[i]) ? Answer::Yes : Answer::No;
        g_open.store(false, std::memory_order_release);
        coop::content_policy::offer::SubmitAnswer(snap.token, snap.hostKey, snap.nick, choices, g_choices.remember);
    }
}

}  // namespace ui::content_offer_dialog
