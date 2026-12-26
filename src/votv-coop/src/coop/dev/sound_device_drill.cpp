// coop/dev/sound_device_drill.cpp -- see coop/dev/sound_device_drill.h.

#include "coop/dev/sound_device_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/session/rig_verdict.h"
#include "ue_wrap/core/field_io.h"
#include "ue_wrap/world/world_singleton.h"

#include <string>

namespace coop::dev::sound_device_drill {
namespace {

namespace RV = coop::rig_verdict;
namespace SD = ue_wrap::sound_device_ids;

}  // namespace

SD::Drill Armed() {
    static const SD::Drill armed = [] {
        const std::string v = coop::config::ResolveEnum(::coop::config_registry::rows::sound_device_drill);
        return v == "freed" ? SD::Drill::Freed : v == "red" ? SD::Drill::FreedNoCopy : SD::Drill::Off;
    }();
    return armed;
}

void Tick() {
    static bool said = false;
    if (said || Armed() == SD::Drill::Off) return;
    // The game's own variable, filled by a script as its answer arrives; one array read a frame, in this drill alone. A list
    // that never comes, or comes empty, ends on the rig's time bound, which can only say INVALID.
    void* const gamemode = ue_wrap::world_singleton::Gamemode();
    const int names = gamemode ? ue_wrap::field_io::ArrayPropertyNum(gamemode, L"availableAudioDevices") : 0;
    if (names <= 0) return;
    said = true;
    const int pages = SD::RecordingPagesFreed(), kept = SD::Kept();
    if (Armed() == SD::Drill::FreedNoCopy)
        RV::Say("sound-devices", RV::Outcome::Fail, "without our copy the game still got %d microphone(s), %d page(s) of their "
                "ids given back", names, pages);
    else if (pages < 1 || names < 2)  // the default device has no id: alone it proves nothing
        RV::Say("sound-devices", RV::Outcome::Invalid, "%d microphone(s) and %d page(s) of their ids given back: one with an "
                "id of its own is needed", names, pages);
    else if (kept < 1)
        RV::Say("sound-devices", RV::Outcome::Fail, "the game has %d microphone(s) and no id was kept for it", names);
    else
        RV::Say("sound-devices", RV::Outcome::Pass, "the game has its %d microphones, read after %d page(s) of their ids were "
                "given back; %d id(s) kept", names, pages, kept);
}

}  // namespace coop::dev::sound_device_drill
