// coop/player/vidcam_hint.cpp -- see coop/player/vidcam_hint.h.
//
// The overlay's Visibility is written in one place, RCM_cameraManager_C::updUI, which sets it from "recording or
// the camera held" (bytecode ground truth, 0.9.0n); the manager calls updUI when a recording begins, pauses,
// resumes or finishes and after checkCamera's drop or put-away branch. So the watch on updUI's end is the whole
// announcement, and nothing is polled.

#include "coop/player/vidcam_hint.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/notice/hint_feed.h"
#include "coop/text/utf8_codec.h"
#include "l10n/l10n.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/devices/video_camera.h"
#include "ue_wrap/engine/input_settings.h"
#include "ue_wrap/engine/world_identity.h"
#include "ue_wrap/facts/function_row.h"

#include <cstdint>
#include <string>

namespace coop::vidcam_hint {
namespace {

namespace VC = ue_wrap::video_camera;
namespace sg = ue_wrap::script_gate;

// A name watch: the manager's class is a new object with each level.
UE_FACT_FN(kRowUpdUI, "vidcam_hint", L"RCM_cameraManager_C", L"updUI", Declared);
constexpr int kTag = 0x56434855;  // 'VCHU'

// Game thread.
VC::View g_view = VC::View::None;  // what the last read said
uint32_t g_world = 0;              // the world generation it was read in; 0 = never
bool g_said = false;               // the line is told once per run of the game
bool g_watchTried = false;

void SayHowToStop() {
    // "rotate" is the action of the right button, which opens a held camera's own screen (mainPlayer's input_RMB).
    const std::string key = coop::text::ToUtf8(ue_wrap::input_settings::KeyLabelOf("rotate"));
    coop::hint_feed::Style style;
    style.keep = coop::hint_feed::Keep::Transient;  // this peer's own notice
    char line[256];
    const bool named = !key.empty() &&
        l10n::Fmt(line, sizeof(line),
                  l10n::T("Recording. To stop it, take the camera in your hand, press %s and click Record/Stop on its screen."),
                  key.c_str()) >= 0;
    coop::hint_feed::Say(
        named ? std::string(line)
              : std::string(l10n::T("Recording. To stop it, take the camera in your hand, open its screen and click Record/Stop.")),
        coop::hint_feed::Kind::Presence, style);
}

// A recording starts where this world's last read said none ran; a paused one still reads Recording, so a resume is no
// start. A world not read yet has an overlay nothing has written, which is None.
void Read() {
    if (g_said) return;
    ue_wrap::world_identity::CurrentWorld();  // the game thread's refresh, so the generation is this world's
    const uint32_t world = ue_wrap::world_identity::Generation();
    VC::View view = VC::View::None;
    if (!VC::ReadView(view)) view = VC::View::None;
    const VC::View before = world == g_world ? g_view : VC::View::None;
    g_view = view;
    g_world = world;
    if (view != VC::View::Recording || before == VC::View::Recording) return;
    g_said = true;
    SayHowToStop();
}

void OnUpdUIPost(const sg::Call&) { Read(); }

}  // namespace

void Install() {
    // Drill red (vidcam_hint_red, off by default): no watch, so no recording is ever said.
    static const bool kRed = coop::config::ResolveFlag(coop::config_registry::rows::vidcam_hint_red);
    if (kRed || g_watchTried) return;
    g_watchTried = true;
    if (!sg::WatchName(kRowUpdUI, kTag, nullptr, &OnUpdUIPost)) {
        UE_LOGE("vidcam_hint: the watch on RCM_cameraManager_C::updUI was refused -- no recording says how it stops");
        return;
    }
    UE_LOGI("vidcam_hint: the watch on RCM_cameraManager_C::updUI is registered -- the video camera's overlay is read "
            "when the game changes it");
    Read();  // an overlay shown before the watch stood
}

}  // namespace coop::vidcam_hint
