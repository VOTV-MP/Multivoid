#include "ui/style.h"

#include <windows.h>

#include "ui/fonts.h"
#include "ui/overlay_backend.h"
#include "ui/scale.h"

#include "ue_wrap/core/log.h"

#include "imgui.h"

namespace ui::style {
namespace {

void ApplyVotvTheme(ImGuiStyle& st) {
    ImGui::StyleColorsDark(&st);

    // VOTV UI: sharp rectangular panels, crisp 1px borders, dark charcoal + warm orange/amber.
    st.WindowRounding    = 0.0f;
    st.ChildRounding     = 0.0f;
    st.FrameRounding     = 0.0f;
    st.PopupRounding     = 0.0f;
    st.ScrollbarRounding = 0.0f;
    st.GrabRounding      = 0.0f;
    st.TabRounding       = 0.0f;

    st.WindowBorderSize  = 1.0f;
    st.ChildBorderSize   = 1.0f;
    st.PopupBorderSize   = 1.0f;
    st.FrameBorderSize   = 1.0f;
    st.TabBorderSize     = 1.0f;

    st.WindowPadding     = ImVec2(14.0f, 12.0f);
    st.FramePadding      = ImVec2(8.0f, 5.0f);
    st.ItemSpacing       = ImVec2(8.0f, 6.0f);
    st.ItemInnerSpacing  = ImVec2(6.0f, 4.0f);
    st.ScrollbarSize     = 14.0f;

    ImVec4* c = st.Colors;
    const ImVec4 orange      (1.00f, 0.486f, 0.00f, 1.00f);  // #FF7C00
    const ImVec4 amber       (1.00f, 0.737f, 0.00f, 1.00f);  // #FFBC00
    const ImVec4 burntAmber  (0.32f, 0.15f,  0.03f, 0.95f);
    const ImVec4 burntBright (0.48f, 0.23f,  0.04f, 1.00f);

    c[ImGuiCol_Text]                 = ImVec4(0.95f, 0.95f, 0.95f, 1.00f);
    c[ImGuiCol_TextDisabled]         = ImVec4(0.62f, 0.62f, 0.62f, 1.00f);
    c[ImGuiCol_WindowBg]             = ImVec4(0.07f, 0.07f, 0.08f, 0.96f);
    c[ImGuiCol_ChildBg]              = ImVec4(0.05f, 0.05f, 0.06f, 0.90f);
    c[ImGuiCol_PopupBg]              = ImVec4(0.07f, 0.07f, 0.08f, 0.98f);
    c[ImGuiCol_Border]               = ImVec4(0.39f, 0.39f, 0.39f, 0.85f);
    c[ImGuiCol_BorderShadow]         = ImVec4(0.00f, 0.00f, 0.00f, 0.00f);

    c[ImGuiCol_FrameBg]              = ImVec4(0.13f, 0.13f, 0.14f, 1.00f);
    c[ImGuiCol_FrameBgHovered]       = ImVec4(0.22f, 0.15f, 0.09f, 1.00f);
    c[ImGuiCol_FrameBgActive]        = burntAmber;

    c[ImGuiCol_TitleBg]              = ImVec4(0.05f, 0.05f, 0.06f, 1.00f);
    c[ImGuiCol_TitleBgActive]        = ImVec4(0.14f, 0.08f, 0.03f, 1.00f);
    c[ImGuiCol_TitleBgCollapsed]     = ImVec4(0.05f, 0.05f, 0.06f, 0.85f);

    c[ImGuiCol_MenuBarBg]            = ImVec4(0.09f, 0.09f, 0.10f, 1.00f);
    c[ImGuiCol_ScrollbarBg]          = ImVec4(0.05f, 0.05f, 0.06f, 0.85f);
    c[ImGuiCol_ScrollbarGrab]        = ImVec4(0.32f, 0.32f, 0.34f, 1.00f);
    c[ImGuiCol_ScrollbarGrabHovered] = orange;
    c[ImGuiCol_ScrollbarGrabActive]  = amber;

    c[ImGuiCol_CheckMark]            = orange;
    c[ImGuiCol_SliderGrab]           = orange;
    c[ImGuiCol_SliderGrabActive]     = amber;

    c[ImGuiCol_Button]               = ImVec4(0.15f, 0.15f, 0.16f, 1.00f);
    c[ImGuiCol_ButtonHovered]        = burntAmber;
    c[ImGuiCol_ButtonActive]         = burntBright;

    c[ImGuiCol_Header]               = burntAmber;
    c[ImGuiCol_HeaderHovered]        = ImVec4(0.40f, 0.19f, 0.04f, 1.00f);
    c[ImGuiCol_HeaderActive]         = burntBright;

    c[ImGuiCol_Separator]            = ImVec4(0.30f, 0.30f, 0.32f, 0.80f);
    c[ImGuiCol_SeparatorHovered]     = orange;
    c[ImGuiCol_SeparatorActive]      = amber;

    c[ImGuiCol_ResizeGrip]           = ImVec4(1.00f, 0.49f, 0.00f, 0.25f);
    c[ImGuiCol_ResizeGripHovered]    = ImVec4(1.00f, 0.49f, 0.00f, 0.65f);
    c[ImGuiCol_ResizeGripActive]     = orange;

    c[ImGuiCol_Tab]                  = ImVec4(0.12f, 0.12f, 0.13f, 1.00f);
    c[ImGuiCol_TabHovered]           = burntAmber;
    c[ImGuiCol_TabSelected]          = burntBright;
    c[ImGuiCol_TabSelectedOverline]  = orange;

    c[ImGuiCol_TableHeaderBg]        = ImVec4(0.11f, 0.09f, 0.07f, 1.00f);
    c[ImGuiCol_TableBorderStrong]    = ImVec4(0.39f, 0.39f, 0.39f, 0.80f);
    c[ImGuiCol_TableBorderLight]     = ImVec4(0.24f, 0.24f, 0.25f, 0.60f);
    c[ImGuiCol_TableRowBg]           = ImVec4(0.00f, 0.00f, 0.00f, 0.00f);
    c[ImGuiCol_TableRowBgAlt]        = ImVec4(1.00f, 1.00f, 1.00f, 0.03f);

    c[ImGuiCol_TextSelectedBg]       = ImVec4(1.00f, 0.49f, 0.00f, 0.35f);
    c[ImGuiCol_NavCursor]            = amber;
}

}  // namespace

void Rebuild() {
    ImGuiStyle& st = ImGui::GetStyle();
    st = ImGuiStyle();
    ApplyVotvTheme(st);
    const float f = ui::scale::Ui();
    st.ScaleAllSizes(f);

    static int sDrill = -1;
    if (sDrill == -1) {
        char v[8]{};
        sDrill = (::GetEnvironmentVariableA("VOTVCOOP_CURSOR_SCALE_DRILL", v, sizeof(v)) > 0 &&
                  v[0] == '1') ? 1 : 0;
    }
    if (!sDrill) st.MouseCursorScale = (f < 1.0f) ? 1.0f : static_cast<float>(static_cast<int>(f));

    if (!(st.MouseCursorScale >= 1.0f))
        UE_LOGE("ui::style: MouseCursorScale=%.3f at uiScale=%.3f -- software cursor invisible",
                st.MouseCursorScale, f);
    else
        UE_LOGI("ui::style: VOTV theme rebuilt (uiScale=%.3f, MouseCursorScale=%.3f)",
                f, st.MouseCursorScale);
}

void MaybeRescale(HWND hwnd) {
    RECT rc{};
    const bool haveRect = hwnd && ::GetClientRect(hwnd, &rc) != 0;
    if (haveRect)
        ui::scale::NoteViewport(static_cast<float>(rc.right - rc.left),
                                static_cast<float>(rc.bottom - rc.top));
    ui::scale::ApplyRowIfChanged();
    ui::fonts::ApplyRowsIfChanged();
    if (!ui::scale::ConsumeRebuild()) return;
    ui::fonts::Load();
    overlay_backend::InvalidateDeviceObjects();
    Rebuild();
}

}  // namespace ui::style