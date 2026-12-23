// ui/dev_panes.cpp -- see ui/dev_panes.h.

#include "ui/dev_panes.h"

#include "coop/dev/ragdoll_bone_overlay.h"
#include "coop/dev/restore_vitals.h"
#include "coop/permissions/grants_core.h"
#include "coop/session/local_grants.h"

#include <cctype>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "imgui.h"

namespace ui::dev_panes {

// ---- feature controls (each calls a plain function its module exposes) -------

// A local pane touches only this machine: the host's grant (coop/session/local_grants). What writes the shared
// world (items, points, events, weather, the clock, creatures) is in the Tools window (ui/host_tools), translated.
constexpr const char* kNotAllowedLine = "The host has not allowed this.";

void RenderStaminaLow() {
    if (coop::session::local_grants::Has(coop::permissions::grants::Projected::Stamina)) {
        if (ImGui::Button("Set stamina low")) coop::dev::restore_vitals::SetStaminaLow();
        ImGui::SameLine();
        ImGui::TextDisabled("(local test -- sleep/energy=10 -> exhausted; nameplate syncs)");
    } else {
        ImGui::TextDisabled("%s", kNotAllowedLine);
    }
}

void RenderRagdollBones() {
    if (!coop::session::local_grants::Has(coop::permissions::grants::Projected::Overlay)) {
        ImGui::TextDisabled("%s", kNotAllowedLine);
        return;
    }
    namespace RB = coop::dev::ragdoll_bone_overlay;
    bool on = RB::IsEnabled();
    if (ImGui::Checkbox("Ragdoll bone skeleton", &on)) RB::SetEnabled(on);
    ImGui::SameLine();
    ImGui::TextDisabled("(lines between every bone of an ACTIVE ragdoll body)");
    ImGui::TextDisabled("The native ragdoll (C key / faint / trip) is an invisible separate actor;");
    ImGui::TextDisabled("orange = your own ragdoll, cyan = a fallen peer's body (its own Mesh, or the plush).");
}

}  // namespace ui::dev_panes
