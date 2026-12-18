// ue_wrap/desk/desk_effects.cpp -- the console desk's desk-input apply surface: the scan charge's target, the playback volume's
// component, and the verbs the playback, scan and canvas mirrors replay. Split from console_desk.cpp; the offsets and verbs are
// the desk class's own (console_desk_detail.h). See ue_wrap/desk/console_desk.h.

#include "ue_wrap/desk/console_desk.h"

#include "console_desk_detail.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/component_calls.h"
#include "ue_wrap/core/ftext_utils.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/desk/coords_panel.h"

#include <string>

namespace ue_wrap::console_desk {

using namespace detail;

namespace R = ue_wrap::reflection;

namespace {

void* DeskAudioComponent(int32_t off) {
    void* d = Instance();
    if (!d || off < 0) return nullptr;
    void* c = *reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(d) + off);
    return (c && R::IsLive(c)) ? c : nullptr;
}

}  // namespace

// The desk-input apply surface.

bool ReadMaxCooldown(float& out) {
    void* d = Instance();
    if (!d || g_offMaxCooldown < 0) return false;
    out = *reinterpret_cast<float*>(reinterpret_cast<uint8_t*>(d) + g_offMaxCooldown);
    return true;
}

bool ReadPrecMult(float& out) {
    void* d = Instance();
    if (!d || g_offPrecMult < 0) return false;
    out = *reinterpret_cast<float*>(reinterpret_cast<uint8_t*>(d) + g_offPrecMult);
    return true;
}

bool ApplyPlayVolumeEffects(int32_t value) {
    // The atlas volume setter's live-apply half: the signal sound's volume multiplier, the value
    // over ten clamped to a tenth and five. The raw field write is the caller's.
    void* comp = DeskAudioComponent(g_offSignalSound);
    if (!comp) return false;
    float mult = static_cast<float>(value) / 10.0f;
    if (mult < 0.1f) mult = 0.1f;
    if (mult > 5.0f) mult = 5.0f;
    return ue_wrap::component_calls::SetVolumeMultiplier(comp, mult);
}

bool ApplyVisualizerMode(bool spectrogram) {
    void* d = Instance();
    if (!d || !g_setCanvasFn || !g_endCanvasFn) return false;
    // setCanvas dereferences the desk's screen widget (its visualizer images); with the widget not
    // live the verb would write the flag and skip the picture, so the caller is told to try later.
    if (!AtlasWidget()) return false;
    ue_wrap::ParamFrame f(g_setCanvasFn);
    if (!f.valid() || !f.Set<bool>(L"visualizerMode", spectrogram) || !ue_wrap::Call(d, f)) return false;
    return ue_wrap::component_calls::CallParamless(d, g_endCanvasFn);
}

bool RepaintRemap() {
    void* d = Instance();
    void* fn = g_refresh[kRefreshRemap].fn;
    // updRemap writes the screen widget's SARV text and the visualizer materials: refused while that
    // widget is not live (the Blueprint would log a None access and paint nothing).
    if (!d || !fn || !AtlasWidget()) return false;
    return ue_wrap::component_calls::CallParamless(d, fn);
}

bool RepaintCapLevel() {
    void* d = Instance();
    // upgraded_pcUpgrades writes the screen widget's cap text: refused while that widget is not live, as updRemap.
    if (!d || !AtlasWidget()) return false;
    void* fn = R::FindDispatchFunctionCached(R::ClassOf(d), L"upgraded_pcUpgrades");
    return fn && ue_wrap::component_calls::CallParamless(d, fn);
}

bool ReadCapLabel(std::wstring& tag, std::wstring& text) {
    void* d = Instance();
    void* w = AtlasWidget();
    if (!d || !w) return false;
    static int32_t sOffButton = -1, sOffText = -1, sOffTags = -1, sOffTextBlockText = -1;
    if (sOffButton < 0) sOffButton = R::FindPropertyOffset(R::ClassOf(d), L"button_comp_maxLevel");
    if (sOffText < 0) sOffText = R::FindPropertyOffset(R::ClassOf(w), L"text_comp_maxlvl");
    if (sOffTags < 0)
        if (void* ac = R::FindClass(L"ActorComponent")) sOffTags = R::FindPropertyOffset(ac, L"ComponentTags");
    if (sOffTextBlockText < 0)
        if (void* tb = R::FindClass(L"TextBlock")) sOffTextBlockText = R::FindPropertyOffset(tb, L"Text");
    if (sOffButton < 0 || sOffText < 0 || sOffTags < 0 || sOffTextBlockText < 0) return false;
    void* button = *reinterpret_cast<void**>(static_cast<uint8_t*>(d) + sOffButton);
    void* block = *reinterpret_cast<void**>(static_cast<uint8_t*>(w) + sOffText);
    if (!button || !R::IsLive(button) || !block || !R::IsLive(block)) return false;
    struct NameArray { const R::FName* data; int32_t num; int32_t max; };
    const auto* tags = reinterpret_cast<const NameArray*>(static_cast<const uint8_t*>(button) + sOffTags);
    tag = tags->data && tags->num > 0 ? R::ToString(tags->data[0]) : std::wstring{};
    text = ue_wrap::ftext_utils::FTextToString(static_cast<const uint8_t*>(block) + sOffTextBlockText);
    return true;
}

bool PlayScanEffects() {
    void* d = Instance();
    if (!d || !g_spawnDirsFn) return false;
    // A null guard: the scan-arrows verb dereferences the coordinates widget's canvas, so skip
    // the replay while the desk's screen widget is not live yet (the caller logs once).
    if (!ue_wrap::coords_panel::Instance()) return false;
    // The beep no longer plays here: the presser's organic ping sound rides the desk
    // sound-effect audio lane, and this replay keeps only the visual (the arrow widgets).
    return ue_wrap::component_calls::CallParamless(d, g_spawnDirsFn);
}

bool CallDeckPlaySignal() {
    void* d = Instance();
    return d && ue_wrap::component_calls::CallParamless(d, g_playSignalFn);
}

bool CallDeckStopSound() {
    void* d = Instance();
    return d && ue_wrap::component_calls::CallParamless(d, g_stopSoundFn);
}

}  // namespace ue_wrap::console_desk
