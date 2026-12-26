// coop/dev/nameplate_drill_skins.h -- [dev] the skins leg of the nameplate drill's hold arm: client 1's puppet wears skins in
// turn, and each plate stands above the top of its mesh.
//
// The style is Minimal. Client 1 is told to turn away and then to the host (a standing puppet's body follows a look only
// from 60 degrees off), and after Dr. Kel to look down and back: his head bone's height in the reference pose, read in the
// two poses, agrees within 0.5 cm. The puppet puts on dr_kel, the Omega and Krampus kerfurs and the four scientists (one the
// paks do not hold is skipped and named; the converted scientists carry Dr. Kel's bounds, so their pictures judge them); for
// each the host's view closes on the head and the plate and takes nameplate_hold_<skin>.png. FAIL when the plate's lift
// differs from 33 cm plus what the mesh takes over its head bone more than Dr. Kel's (held to 33..90), or the plate's bottom
// is under the mesh's projected top; the red nameplate_hold_red=lift (33 cm for every skin) FAILs on the first taller head.
// INVALID when no skin is taller than Dr. Kel, or a read or a bound failed. SkinsEnd puts the skin and the view back. Game
// thread.

#pragma once

#include "coop/dev/nameplate_drill_style.h"

#include <cstdint>
#include <string>
#include <string_view>

namespace coop::net { class Session; }

namespace coop::dev::nameplate_drill_skins {

// The host's cues to client 1: look away from the host, look at it, look down at its feet, level again.
inline constexpr std::string_view kAwayCue = "[nameplate-drill] host skins away";
inline constexpr std::string_view kFaceCue = "[nameplate-drill] host skins face";
inline constexpr std::string_view kDownCue = "[nameplate-drill] host skins down";
inline constexpr std::string_view kBackCue = "[nameplate-drill] host skins back";

using Run = coop::dev::nameplate_drill_style::Run;

// Host, once per tick after the hold arm's bubble leg. Going until the verdict is known; then `why` holds its reason.
Run SkinsTick(uint64_t nowMs, std::string& why);

// Host, on every outcome. A no-op when the leg never ran.
void SkinsEnd();

// Client 1: turns its view as each cue says.
void TickClient(coop::net::Session& session);

}  // namespace coop::dev::nameplate_drill_skins
