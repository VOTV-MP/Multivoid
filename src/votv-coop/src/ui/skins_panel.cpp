// ui/skins_panel.cpp -- see ui/skins_panel.h.

#include "ui/skins_panel.h"

#include "l10n/l10n.h"

#include "coop/player/local_body.h"
#include "coop/player/skin_registry.h"
#include "coop/player/skin_preview.h"  // the live in-world mannequin preview on hover
#include "ui/f1_search.h"
#include "ui/help_marker.h"
#include "ui/overlay_backend.h"
#include "ui/palette.h"
#include "ui/scale.h"
#include "ui/status_label.h"

#include <cstdio>
#include <map>
#include <string>

#include "imgui.h"

namespace ui::skins_panel {
namespace {

struct Preview {
    void* srv = nullptr;  // the backend's texture handle; drawn through overlay_backend::TextureRef
    int   w = 0, h = 0;
    bool  tried = false;  // one decode attempt per file per rescan
};

std::map<std::string, Preview> g_previews;
bool g_scanned = false;

constexpr float kTileW = 112.f;   // tile content width (1080p-authored; S() at use)
constexpr float kTileImgH = 112.f;

const Preview& PreviewFor(const coop::skins::SkinEntry& e) {
    Preview& p = g_previews[e.name];
    if (!p.tried) {
        p.tried = true;
        if (!e.previewPath.empty())
            p.srv = ui::overlay_backend::CreateTextureFromImageFile(e.previewPath.c_str(), &p.w, &p.h);
    }
    return p;
}

const ui::f1_search::Entry kSearch[] = {
    {"Appearance", "Skins", "skins", L10N_MARK("Skins"),
     L10N_MARK("Your body skin -- what you see looking down and what others see. Your choice is saved and restored "
               "when you rejoin."),
     "character model body outfit costume appearance look clothes dress scientist pak mannequin change swap"},
    {"Appearance", "Skins", "refresh_list", L10N_MARK("Refresh list"), nullptr,
     "reload rescan paks skins mods new files"},
};
const ui::f1_search::Registrar kSearchReg(kSearch);

const char kHelpId = 0;   // the help marker's id: its address

// The Skins help, translated and joined. Render thread only: the buffer is the one the marker's tip reads.
const char* SkinsHelp() {
    static char help[1024];
    std::snprintf(help, sizeof(help), "%s %s %s %s",
                  l10n::T("Skins come from .pak files under Content/Paks/LogicMods "
                          "(any subfolder). One pak may carry several skins -- the four "
                          "scientists ship together in scientists.pak."),
                  l10n::T("Preview tile = <skin name>.png/.bmp beside the pak."),
                  l10n::T("Players without that pak see the default kel body instead."),
                  l10n::T("A pak that carries no skin (another mod's) is dropped from this "
                          "list once the game has been asked -- it is not a skin."));
    return help;
}

}  // namespace

// The catalog is OURS (render thread); the verdict is the game thread's. Hand it a COPY of
// the names -- never the vector -- so neither thread can see the other's storage move.
void PublishNamesForResolve(const std::vector<coop::skins::SkinEntry>& entries) {
    std::vector<std::string> names;
    names.reserve(entries.size());
    for (const auto& e : entries) names.push_back(e.name);
    coop::skins::RequestUsabilityScan(std::move(names));
}

void Render() {
    if (!g_scanned) {
        g_scanned = true;
        PublishNamesForResolve(coop::skins::Entries(true));
    }
    const auto& entries = coop::skins::Entries();
    const std::string current = coop::local_body::LocalSkinNameCopy();

    ImGui::TextWrapped("%s", l10n::T("Your body skin -- what you see looking down and what others see. "
                                     "Your choice is saved and restored when you rejoin."));
    ui::f1_search::Anchor("skins");
    // Where skins come from is for whoever adds one: it sits behind a marker, so the first skin is the first thing below.
    // The marker puts the four lines together only while its tip is shown.
    ImGui::SameLine();
    ui::help_marker::HelpMarkerBuilt(&kHelpId, &SkinsHelp);
    if (ImGui::Button(l10n::Label(l10n::T("Refresh list"), "refresh_list"))) {
        PublishNamesForResolve(coop::skins::Entries(true));
        // Release the cached preview textures before dropping the map -- clearing
        // alone leaks one texture+SRV per preview per refresh.
        for (auto& [name, pv] : g_previews)
            ui::overlay_backend::DestroyTexture(pv.srv);
        g_previews.clear();
    }
    ui::f1_search::Anchor("refresh_list");
    ImGui::SameLine();
    char currentLine[256];
    l10n::Fmt(currentLine, sizeof(currentLine), l10n::T("current: %s"), current.c_str());
    ImGui::TextDisabled("%s", currentLine);
    ImGui::Separator();

    // gmod-style tile grid: as many tiles per row as the pane fits.
    using ui::scale::S;
    const float tileW = S(kTileW), tileImgH = S(kTileImgH);
    const float availW = ImGui::GetContentRegionAvail().x;
    const float cellW = tileW + ImGui::GetStyle().ItemSpacing.x;
    int perRow = static_cast<int>(availW / cellW);
    if (perRow < 1) perRow = 1;

    int i = 0;
    std::string hoveredName;  // the tile under the cursor -> live mannequin preview
    for (const auto& e : entries) {
        // A PAK IS NOT A SKIN. The scan lists the stem of every .pak under LogicMods, so
        // another mod's pak lands here and resolves to no mesh anywhere; offering it is how
        // a player picked one and diverged every peer to the native kel. `Unknown` stays
        // VISIBLE on purpose -- it means the game thread has not been asked yet (a couple of
        // entries per tick), not that the skin is bad, and hiding it would make the grid
        // shuffle while the player looks at it.
        if (coop::skins::UsabilityOf(e.name) == coop::skins::Usable::No) continue;
        if (i % perRow != 0) ImGui::SameLine();
        ++i;
        ImGui::PushID(e.name.c_str());
        ImGui::BeginGroup();

        const bool isCurrent = (e.name == current);
        const Preview& pv = PreviewFor(e);
        if (isCurrent) {
            ImGui::PushStyleColor(ImGuiCol_Button, ui::palette::kButtonCurrent);
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ui::palette::kButtonCurrentHover);
            ImGui::PushStyleColor(ImGuiCol_ButtonActive, ui::palette::kButtonCurrentActive);
        }
        bool clicked;
        if (pv.srv) {
            // Fit the image into the tile box preserving aspect.
            float iw = tileW, ih = tileImgH;
            if (pv.w > 0 && pv.h > 0) {
                const float s = (tileW / pv.w < tileImgH / pv.h) ? tileW / pv.w
                                                                  : tileImgH / pv.h;
                iw = pv.w * s; ih = pv.h * s;
            }
            // The reference is asked for on every draw: a backend re-init changes the device id behind the handle.
            clicked = ImGui::ImageButton("##tile", ui::overlay_backend::TextureRef(pv.srv), ImVec2(iw, ih));
        } else {
            clicked = ImGui::Button(e.name == coop::skins::kNativeSkinName
                                        // deslop: allow hard-wrap -- a two-line label on a square tile: the name, then "(default)"
                                        ? l10n::Label(l10n::T("Dr. Kel\n(default)"), "dr_kel_default_")
                                        : l10n::Label(l10n::T("(no preview)"), "_no_preview_"),
                                    ImVec2(tileW, tileImgH));
        }
        // Hover -> live mannequin preview of this skin.
        if (ImGui::IsItemHovered()) hoveredName = e.name;
        if (isCurrent) ImGui::PopStyleColor(3);
        // Name line under the tile, clipped to the tile width.
        ImGui::PushTextWrapPos(ImGui::GetCursorPos().x + tileW);
        if (isCurrent) ImGui::TextColored(ui::palette::kOkTextBright, "%s", e.name.c_str());
        else           ImGui::TextUnformatted(e.name.c_str());
        ImGui::PopTextWrapPos();
        // The chosen skin says so in a word: the tile's colour and border are only the second carrier.
        if (isCurrent) ui::status_label::StatusLabel(ui::status_label::Status::Ok, l10n::T("Current"));

        if (clicked && !isCurrent) coop::local_body::RequestSkin(e.name);
        ImGui::EndGroup();
        ImGui::PopID();
    }
    // The live in-world mannequin preview -- show the hovered skin, else the
    // current one. Runs every frame this section is visible; skin_preview::Tick
    // (game thread) spawns/despawns the mannequin by this keep-alive.
    coop::skin_preview::Activate(hoveredName.empty() ? current : hoveredName);
}

}  // namespace ui::skins_panel
