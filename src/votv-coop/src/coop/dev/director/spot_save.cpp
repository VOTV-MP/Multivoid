// coop/dev/director/spot_save.cpp -- see coop/dev/director/spot_save.h.
//
// The replies are plain English, as the settings commands' are (coop/commands/settings_commands.cpp); only the
// registry's own refusal of a guest is translated, on the guest's side.

#include "coop/dev/director/spot_save.h"

#include "coop/commands/command_dispatcher.h"
#include "coop/commands/command_registry.h"
#include "coop/dev/director/director.h"
#include "coop/dev/director/routes.h"
#include "coop/dev/director/stand_check.h"
#include "coop/mod_data/data_place.h"
#include "coop/player/players_registry.h"
#include "coop/player/shelter_spot.h"
#include "coop/text/utf8_codec.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_pawn.h"

#include <cmath>
#include <cstddef>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>

namespace coop::director::spot_save {
namespace {

namespace E = ue_wrap::engine;

// The longest name, in bytes.
constexpr size_t kNameMaxBytes = 60;
constexpr const wchar_t* kFileName = L"dev_spots.txt";

// Why the name cannot be kept, or null. A tab or a line break would split the file's line; the other control
// characters are the ones the chat strips.
const char* NameRefusal(const std::string& name) {
    if (name.size() > kNameMaxBytes) return "That name is too long.";
    if (name.find('\t') != std::string::npos || coop::text::SanitizeUtf8(name.data(), name.size()) != name)
        return "A name cannot hold tabs or control characters.";
    return nullptr;
}

// The route's length from the place to the fixed anchor a walk is staged from (the base's bed spot, else the KPP
// gate); false when no route leads there. A place already within reach of the anchor is a route of nothing, which
// RouteInLegs does not answer.
bool WalkOut(void* me, const ue_wrap::FVector& at, float* lengthCm) {
    const coop::shelter_spot::Target anchor = coop::shelter_spot::Choose(me);
    const ue_wrap::FVector to{anchor.x, anchor.y, anchor.z};
    const float reachCm = DirectorGoal{}.reachCm;
    *lengthCm = 0.f;
    if (std::hypot(at.X - to.X, at.Y - to.Y) <= reachCm) return true;
    return RouteInLegs(me, at, to, reachCm, lengthCm);
}

bool Append(const std::string& line) {
    const std::wstring& dir = coop::data_place::PersonalDir();
    if (dir.empty()) return false;
    std::ofstream out(std::filesystem::path(dir) / kFileName, std::ios::app | std::ios::binary);
    if (!out.is_open()) return false;
    out << line << '\n';
    out.flush();
    return out.good();
}

void SaveHandler(coop::commands::Context& ctx) {
    // The node is not granted by default, but a grant or a wildcard could cover it, and the place read below is the
    // host's own: whoever else asks gets the registry's refusal.
    if (!ctx.caller.isOperator) {
        ctx.Reply(coop::commands::NotGiven("/" + ctx.registry.PathOf(ctx.spec)));
        return;
    }
    const std::string& name = ctx.texts[0];
    if (const char* refusal = NameRefusal(name)) {
        ctx.Reply(refusal);
        return;
    }
    void* const me = coop::players::Registry::Get().Local();
    ue_wrap::FVector at{};
    if (!me || !E::TryGetActorLocation(me, at)) {
        ctx.Reply("Your place could not be read, so nothing was saved.");
        return;
    }
    const ue_wrap::FRotator view = E::GetCameraRotation();

    ue_wrap::FVector stand{};
    const char* why = "";
    const bool stands = CheckedStand(me, at, at.Z - E::GetActorCharacterHalfHeight(me), nullptr, &stand, &why);
    float walkCm = 0.f;
    const bool walks = WalkOut(me, at, &walkCm);

    char walk[32] = "none";
    if (walks) std::snprintf(walk, sizeof(walk), "%.0f", walkCm / 100.f);
    char place[128];
    std::snprintf(place, sizeof(place), "%.1f\t%.1f\t%.1f\t%.1f\t%.1f", at.X, at.Y, at.Z, view.Yaw, view.Pitch);
    const std::string judged = std::string("stand=") + (stands ? "ok" : why) + "\twalk=" + walk;
    const bool written = Append(name + '\t' + place + '\t' + judged);

    UE_LOGI("spot_save: '%s' at (%.1f, %.1f, %.1f) yaw %.1f pitch %.1f, stand=%s walk=%s, %s",
            ue_wrap::log::Text(name).c_str(), at.X, at.Y, at.Z, view.Yaw, view.Pitch, stands ? "ok" : why, walk,
            written ? "written" : "NOT written");

    const std::string quoted = "\"" + name + "\"";
    if (!written)
        ctx.Reply("Could not save " + quoted + ": the file could not be written.");
    else if (!stands)
        ctx.Reply("Saved " + quoted + ", but a bot cannot be put here: " + why + ".");
    else if (!walks)
        ctx.Reply("Saved " + quoted + ": a bot can stand here, but has no way out on foot.");
    else
        ctx.Reply("Saved " + quoted + ": a bot can stand here and walk out.");
}

}  // namespace

bool Register(coop::commands::Registry& reg) {
    coop::commands::CommandSpec c;
    c.name = "save";
    c.description = "Saves the place you stand at under a name.";
    c.args = {{"name", coop::commands::ArgKind::Rest, false}};
    c.handler = &SaveHandler;
    return reg.Register(c, nullptr);
}

}  // namespace coop::director::spot_save
