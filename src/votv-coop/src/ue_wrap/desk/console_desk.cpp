// ue_wrap/desk/console_desk.cpp -- see ue_wrap/desk/console_desk.h.

#include "ue_wrap/desk/console_desk.h"

#include "console_desk_detail.h"
#include "ue_wrap/core/object_index.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/class_ready.h"
#include "ue_wrap/core/field_io.h"  // ArrayPropertyNum
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"

#include <cstdio>
#include <cstring>
#include <string>

namespace ue_wrap::console_desk {

using namespace detail;

namespace {

namespace R = ue_wrap::reflection;

void* g_cls = nullptr;
void* g_instance = nullptr;
R::SlotId g_instanceIdx;

// Field offsets, resolved by property name (recook-robust). Named variables, each bound to
// its wire name by the resolve rows below: a positional table with magic indices would let a
// removed row silently shift every later index, while a named dereference cannot shift.
int32_t g_offDlPoFilterSpeed = -1;      // float
int32_t g_offDlFrFilterSpeed = -1;      // float
int32_t g_offCoordCooldown = -1;        // float
int32_t g_offPlayVolume = -1;           // int32
int32_t g_offDlPolarityDir = -1;        // int32
int32_t g_offCompMaxLevel = -1;         // int32
int32_t g_offPlaySelectIndex = -1;      // int32
int32_t g_offDlActiveFrFilter = -1;     // bool
int32_t g_offDlActivePoFilter = -1;     // bool
int32_t g_offActivePlay = -1;           // bool
int32_t g_offActiveDownload = -1;       // bool
int32_t g_offActiveCoords = -1;         // bool
int32_t g_offActiveComp = -1;           // bool
int32_t g_offCoordIsPing = -1;          // bool
int32_t g_offRemapValue = -1;           // FVector2D: X the lower bound, Y the upper
int32_t g_offVisualizerMode = -1;       // bool
// The derived download-allowed flag is not a field here (see the header), and the comp-pane
// fields live in ue_wrap/desk/comp_pane; the comp max level stays, since it rides the
// desk-state marshal.
int32_t g_offCoordCoordLog2Text = -1;   // FString -- the LIVE log (coord_coordLogText is dead)

struct FieldSlot { const wchar_t* name; int32_t* off; };
FieldSlot g_fields[] = {
    { L"remapValue",          &g_offRemapValue },
    { L"visualizerMode",      &g_offVisualizerMode },
    { L"DL_poFilterOffset",   &g_offDlPoFilterOffset },
    { L"DL_FrFilterOffset",   &g_offDlFrFilterOffset },
    { L"DL_poFilterSpeed",    &g_offDlPoFilterSpeed },
    { L"DL_FrFilterSpeed",    &g_offDlFrFilterSpeed },
    { L"DL_downloading",      &g_offDlDownloading },
    { L"DL_resDetecPercent",  &g_offDlResDetecPercent },
    { L"coord_cooldown",      &g_offCoordCooldown },
    { L"play_volume",         &g_offPlayVolume },
    { L"DL_PolarityDir",      &g_offDlPolarityDir },
    { L"comp_maxLevel",       &g_offCompMaxLevel },
    { L"play_selectIndex",    &g_offPlaySelectIndex },
    { L"DL_activeFrFilter",   &g_offDlActiveFrFilter },
    { L"DL_activePoFilter",   &g_offDlActivePoFilter },
    { L"active_play",         &g_offActivePlay },
    { L"active_download",     &g_offActiveDownload },
    { L"active_coords",       &g_offActiveCoords },
    { L"active_comp",         &g_offActiveComp },
    { L"coord_isPing",        &g_offCoordIsPing },
    { L"coord_coordLog2Text", &g_offCoordCoordLog2Text },
};

// The parameterless screen-refresh verbs WriteScalars runs after the raw writes, the update family
// the game's own apply chain uses, so a mirror repaints through the blueprint's own painters (LEDs,
// toggles, text panes). The comp repaint takes a condition and is dispatched separately.
//
// One of them writes PLAYER state: updToggles ends by nulling the local player's lookAtComponent,
// the game invalidating its look-at cache after a real press. Called on a clock, that invalidation
// rebuilds the whole action row under a held aim at the clock's rate (the measurement is in
// docs/coop-dispatch-visibility.md), so a verb here runs only on an edge that changed a scalar IT
// paints, and never from a periodic caller. That is why callers name PAINTERS rather than taking
// the whole chain: a cooldown charge, which ships every 250 ms while a peer holds the scan, paints
// nothing, since no verb below reads coord_cooldown. Each verb's scalar dependencies, read off its
// bytecode, are on its row in the array; none of them reads a SIM output (updRemap reads only
// remapValue), which is why WriteSimOutputs runs none of them.
}  // namespace

namespace detail {
// ORDER IS THE CONTRACT: slot i is Painter bit i (console_desk.h). A caller selects verbs by those
// bits, so re-ordering this array silently re-points every selection.
RefreshSlot g_refresh[kRefreshCount] = {
    { L"updText",            nullptr },   // kPaintText
    { L"updToggles",         nullptr },   // kPaintToggles
    { L"updPolarity",        nullptr },   // kPaintPolarity
    { L"updVolume",          nullptr },   // kPaintVolume
    { L"updCoordLights",     nullptr },   // kPaintCoordLights
    { L"updPlaybackLights",  nullptr },   // kPaintPlaybackLights
    { L"updPolarityLights",  nullptr },   // kPaintPolarityLights
    { L"updMaxLevelLights",  nullptr },   // kPaintMaxLevelLights
    { L"updateCoordCoords",  nullptr },   // kPaintCoordCoords
    { L"updRemap",           nullptr },   // kPaintRemap
};
static_assert(kPaintAll == (1u << kRefreshCount) - 1u,
              "a painter verb was added or removed without its Painter bit");
static_assert(kPaintRemap == (1u << kRefreshRemap), "kRefreshRemap is not kPaintRemap's slot");

// The offsets and verbs the other translation units of the wrapper read (console_desk_detail.h).
int32_t g_offDlPoFilterOffset = -1;
int32_t g_offDlFrFilterOffset = -1;
int32_t g_offDlDownloading = -1;
int32_t g_offDlResDetecPercent = -1;
int32_t g_offCoordSignalData = -1;
int32_t g_offDLRow = -1;
int32_t g_offDLData = -1;
int32_t g_offDLFrData = -1;
int32_t g_offDLPoData = -1;
int32_t g_offRowSignalName = -1;
int32_t g_offRowMesh = -1;
int32_t g_offRowDisplayName = -1;
int32_t g_offRowRing = -1;
int32_t g_offRowAsActor = -1;
int32_t g_offRowRot[4] = {-1, -1, -1, -1};
int32_t g_offRowType = -1;
int32_t g_offRowFreq = -1;
int32_t g_offRowQual = -1;
void*   g_formDownloadFn = nullptr;
int32_t g_offMaxCooldown = -1;
int32_t g_offPrecMult = -1;
int32_t g_offSignalSound = -1;
void*   g_stopSoundFn = nullptr;
void*   g_playSignalFn = nullptr;
void*   g_spawnDirsFn = nullptr;
void*   g_setCanvasFn = nullptr;
void*   g_endCanvasFn = nullptr;
}  // namespace detail

namespace {

void* g_writeToCoordLogFn = nullptr;  // writeToCoordLog_2 (the LIVE log writer)
void* g_playPingSoundFn = nullptr;       // playPingSound(NewSound)

// The desk widget to atlas chain, the desk-half seams. The comp-pane texts, cues and sounds
// live in ue_wrap/desk/comp_pane; the component calls (set text, set sound, activate,
// visibility, volume, parameterless call) in ue_wrap/core/component_calls.
int32_t g_offWidget = -1;            // desk.Widget (Uui_consolesAtlas_C*)
void* g_atlasCls = nullptr;
int32_t g_offAtlasUiCoords = -1;     // atlas.ui_coordinates

// The coordinates-panel widget surface lives in ue_wrap/desk/coords_panel; the desk half of
// its instance chain is AtlasUiCoordsSlot below.
void* g_intComsUnfocusedFn = nullptr;   // the desk's unfocus verb, the reset-on-release target

// The desk-input apply surface (the desk input sync): the scan charge's target, the playback
// volume's component, and the verbs the playback and scan mirrors replay.

class_ready::Group* g_deskGroup = nullptr;

// Everything the desk class gave: its offsets and verbs, and the instance found through it. A listing of the class has its
// own, so none survives its unlisting.
void OnDeskGone(void*) {
    g_cls = nullptr;
    g_instance = nullptr;
    g_instanceIdx = {};
    for (auto& f : g_fields) *f.off = -1;
    for (auto& r : g_refresh) r.fn = nullptr;
    g_intComsUnfocusedFn = g_writeToCoordLogFn = g_formDownloadFn = g_playPingSoundFn = nullptr;
    g_stopSoundFn = g_playSignalFn = g_spawnDirsFn = g_setCanvasFn = g_endCanvasFn = nullptr;
    g_offCoordSignalData = g_offDLRow = g_offDLData = g_offDLFrData = g_offDLPoData = -1;
    g_offRowSignalName = g_offRowMesh = g_offRowDisplayName = g_offRowRing = g_offRowAsActor = -1;
    g_offRowType = g_offRowFreq = g_offRowQual = -1;
    for (int32_t& off : g_offRowRot) off = -1;
    g_offWidget = g_offMaxCooldown = g_offPrecMult = g_offSignalSound = -1;
}

// The desk class is loaded, and again each time it is listed anew (class_ready). Refused when a field of the core set is
// missing: the lane stays off for this listing.
bool OnDeskReady(void*, void* const* classes) {
    g_cls = classes[0];
    bool all = true;
    for (auto& f : g_fields) {
        *f.off = R::FindPropertyOffset(g_cls, f.name);
        if (*f.off < 0) all = false;
    }
    for (auto& r : g_refresh) r.fn = R::FindFunction(g_cls, r.name);
    g_intComsUnfocusedFn = R::FindFunction(g_cls, L"intComs_unfocused");
    g_writeToCoordLogFn = R::FindFunction(g_cls, L"writeToCoordLog_2");

    g_offCoordSignalData = R::FindPropertyOffset(g_cls, L"coord_signalData");
    g_offDLRow = R::FindPropertyOffset(g_cls, L"DL_signalDownloadData");
    g_offDLData = R::FindPropertyOffset(g_cls, L"DL_SignalDownloadDLData");
    g_offDLFrData = R::FindPropertyOffset(g_cls, L"DL_frData");
    g_offDLPoData = R::FindPropertyOffset(g_cls, L"DL_poData");
    g_formDownloadFn = R::FindFunction(g_cls, L"formDownload");
    g_playPingSoundFn = R::FindFunction(g_cls, L"playPingSound");
    // The objects table's row type, reached through the property's own struct pointer: a global
    // find by name and class returns null on the live build, while the property chain is
    // deterministic. Members are GUID-mangled, so prefix-resolved.
    if (void* rowStruct = R::PropertyInnerStruct(g_cls, L"DL_signalDownloadData")) {
        struct { int32_t* off; const wchar_t* prefix; } members[] = {
            {&g_offRowSignalName, L"signalName_"}, {&g_offRowMesh, L"mesh_"},
            {&g_offRowDisplayName, L"displayName_"}, {&g_offRowRing, L"ring_"},
            {&g_offRowAsActor, L"asActor_"}, {&g_offRowRot[0], L"rotation_init_"},
            {&g_offRowRot[1], L"rotation_1_"}, {&g_offRowRot[2], L"rotation_2_"},
            {&g_offRowRot[3], L"rotation_3_"}, {&g_offRowType, L"objectType_"},
            {&g_offRowFreq, L"signal_frequency_"}, {&g_offRowQual, L"signal_qualiy_"},
        };
        for (auto& m : members) *m.off = R::FindPropertyOffsetByPrefix(rowStruct, m.prefix);
    }

    g_offWidget = R::FindPropertyOffset(g_cls, L"Widget");

    // The desk-input apply surface.
    g_offMaxCooldown = R::FindPropertyOffset(g_cls, L"coord_maxCooldown");
    g_offPrecMult = R::FindPropertyOffset(g_cls, L"DL_precMult");
    g_offSignalSound = R::FindPropertyOffset(g_cls, L"signalSound");
    g_stopSoundFn = R::FindFunction(g_cls, L"stopSound");
    g_playSignalFn = R::FindFunction(g_cls, L"playSignal");
    g_spawnDirsFn = R::FindFunction(g_cls, L"spawnDirs");
    g_setCanvasFn = R::FindFunction(g_cls, L"setCanvas");
    g_endCanvasFn = R::FindFunction(g_cls, L"endCanvas");

    if (!all) {
        UE_LOGW("console_desk: a desk field is missing -- the desk lane stays off for this listing");
        OnDeskGone(nullptr);
        return false;
    }
    // A one-shot name-to-offset dump, diffable against the previous build's log and the header
    // reference values.
    char dump[900]; size_t dp = 0; int di = 0;
    for (auto& f : g_fields) {
        dp += snprintf(dump + dp, sizeof(dump) - dp, "%ls=0x%X ", f.name, *f.off);
        if (++di == 12) { UE_LOGI("console_desk: offsets[1/2] -- %s", dump); dp = 0; dump[0] = 0; }
    }
    UE_LOGI("console_desk: offsets[2/2] -- %s", dump);
    int fns = 0;
    for (auto& r : g_refresh) if (r.fn) ++fns;
    constexpr size_t kFieldCount = sizeof(g_fields) / sizeof(g_fields[0]);
    UE_LOGI("console_desk: resolved -- %zu/%zu fields, %d/%zu refresh verbs, "
            "writeToCoordLog_2=%s, widget=%s, "
            "catch sig/row/dld=0x%X/0x%X/0x%X rowName/mesh=0x%X/0x%X "
            "form/ping=%s/%s",
            kFieldCount, kFieldCount, fns, kRefreshCount,
            g_writeToCoordLogFn ? "yes" : "NO",
            g_offWidget >= 0 ? "yes" : "NO",
            g_offCoordSignalData, g_offDLRow, g_offDLData,
            g_offRowSignalName, g_offRowMesh,
            g_formDownloadFn ? "yes" : "NO", g_playPingSoundFn ? "yes" : "NO");
    return true;
}

// The atlas widget class is its own group: the desk's core does not wait for it.
bool OnAtlasReady(void*, void* const* classes) {
    g_atlasCls = classes[0];
    g_offAtlasUiCoords = R::FindPropertyOffset(g_atlasCls, L"ui_coordinates");
    return true;
}

void OnAtlasGone(void*) {
    g_atlasCls = nullptr;
    g_offAtlasUiCoords = -1;
}

// The engine string view: data, count including the terminator, capacity.
struct FStringView { wchar_t* data; int32_t num; int32_t max; };

}  // namespace

bool detail::CoreResolved() { return class_ready::IsReady(g_deskGroup); }

bool EnsureResolved() {
    if (!g_deskGroup) {
        static const wchar_t* const kDesk[] = {L"analogDScreenTest_C"};
        static const wchar_t* const kAtlas[] = {L"ui_consolesAtlas_C"};
        g_deskGroup = class_ready::Watch(kDesk, 1, &OnDeskReady, &OnDeskGone, nullptr);
        class_ready::Watch(kAtlas, 1, &OnAtlasReady, &OnAtlasGone, nullptr);
    }
    return CoreResolved();
}

void* Instance() {
    if (g_instance && R::IsLiveAt(g_instance, g_instanceIdx)) return g_instance;
    g_instance = nullptr;
    if (!g_cls) return nullptr;
    // A singleton placed actor, found in the object index's list of its exact class, which the
    // engine's create and delete notifications keep current: a miss costs that list, never a walk of
    // the object array, and every tick's callers miss for as long as no desk exists. Cached and
    // liveness-revalidated.
    struct Found { void* obj; R::SlotId idx; } found{nullptr, {}};
    ue_wrap::object_index::ForEachInstance(g_cls, [](void* ctx, void* obj, int32_t index) {
        auto* f = static_cast<Found*>(ctx);
        if (f->obj || !obj) return;
        if (R::SlotFlags(index) & (R::slot_flags::Dying | R::slot_flags::NotYetReadable)) return;
        if (R::NameStartsWith(R::NameOf(obj), L"Default__")) return;
        f->obj = obj;
        f->idx = R::SlotOf(obj);
    }, &found);
    g_instance = found.obj;
    g_instanceIdx = found.idx;
    return g_instance;
}

bool ReadScalars(Scalars& out) {
    void* d = Instance();
    if (!d || !CoreResolved()) return false;
    out.dlPoFilterOffset  = *OffPtr<float>(d, g_offDlPoFilterOffset);
    out.dlFrFilterOffset  = *OffPtr<float>(d, g_offDlFrFilterOffset);
    out.dlPoFilterSpeed   = *OffPtr<float>(d, g_offDlPoFilterSpeed);
    out.dlFrFilterSpeed   = *OffPtr<float>(d, g_offDlFrFilterSpeed);
    out.dlDownloading     = *OffPtr<float>(d, g_offDlDownloading);
    out.dlResDetecPercent = *OffPtr<float>(d, g_offDlResDetecPercent);
    out.coordCooldown     = *OffPtr<float>(d, g_offCoordCooldown);
    out.playVolume        = *OffPtr<int32_t>(d, g_offPlayVolume);
    out.dlPolarityDir     = *OffPtr<int32_t>(d, g_offDlPolarityDir);
    out.compMaxLevel      = *OffPtr<int32_t>(d, g_offCompMaxLevel);
    out.playSelectIndex   = *OffPtr<int32_t>(d, g_offPlaySelectIndex);
    out.dlActiveFrFilter  = *OffPtr<bool>(d, g_offDlActiveFrFilter);
    out.dlActivePoFilter  = *OffPtr<bool>(d, g_offDlActivePoFilter);
    out.activePlay        = *OffPtr<bool>(d, g_offActivePlay);
    out.activeDownload    = *OffPtr<bool>(d, g_offActiveDownload);
    out.activeCoords      = *OffPtr<bool>(d, g_offActiveCoords);
    out.activeComp        = *OffPtr<bool>(d, g_offActiveComp);
    out.coordIsPing       = *OffPtr<bool>(d, g_offCoordIsPing);
    out.remapMin          = *OffPtr<float>(d, g_offRemapValue);
    out.remapMax          = *OffPtr<float>(d, g_offRemapValue + static_cast<int32_t>(sizeof(float)));
    out.visualizerMode    = *OffPtr<bool>(d, g_offVisualizerMode);
    return true;
}

bool ReadFreqPolData(float& frData, float& poData) {
    void* d = Instance();
    if (!d || g_offDLFrData < 0 || g_offDLPoData < 0) return false;
    frData = *reinterpret_cast<float*>(reinterpret_cast<uint8_t*>(d) + g_offDLFrData);
    poData = *reinterpret_cast<float*>(reinterpret_cast<uint8_t*>(d) + g_offDLPoData);
    return true;
}

bool WriteScalars(const Scalars& in, uint32_t painters) {
    void* d = Instance();
    if (!d || !CoreResolved()) return false;
    *OffPtr<float>(d, g_offDlPoFilterOffset)  = in.dlPoFilterOffset;
    *OffPtr<float>(d, g_offDlFrFilterOffset)  = in.dlFrFilterOffset;
    *OffPtr<float>(d, g_offDlPoFilterSpeed)   = in.dlPoFilterSpeed;
    *OffPtr<float>(d, g_offDlFrFilterSpeed)   = in.dlFrFilterSpeed;
    *OffPtr<float>(d, g_offDlDownloading)     = in.dlDownloading;
    *OffPtr<float>(d, g_offDlResDetecPercent) = in.dlResDetecPercent;
    *OffPtr<float>(d, g_offCoordCooldown)     = in.coordCooldown;
    *OffPtr<int32_t>(d, g_offPlayVolume)      = in.playVolume;
    *OffPtr<int32_t>(d, g_offDlPolarityDir)   = in.dlPolarityDir;
    *OffPtr<int32_t>(d, g_offCompMaxLevel)    = in.compMaxLevel;
    *OffPtr<int32_t>(d, g_offPlaySelectIndex) = in.playSelectIndex;
    *OffPtr<bool>(d, g_offDlActiveFrFilter) = in.dlActiveFrFilter;
    *OffPtr<bool>(d, g_offDlActivePoFilter) = in.dlActivePoFilter;
    *OffPtr<bool>(d, g_offCoordIsPing)      = in.coordIsPing;
    *OffPtr<float>(d, g_offRemapValue)      = in.remapMin;
    *OffPtr<float>(d, g_offRemapValue + static_cast<int32_t>(sizeof(float))) = in.remapMax;
    // visualizerMode is not written here: setCanvas writes it and draws (ApplyVisualizerMode).
    // Repaint through the blueprint's own painters -- only the ones the caller named. The comp-pane
    // repaint lives in ue_wrap/desk/comp_pane.
    for (size_t i = 0; i < kRefreshCount; ++i) {
        if (!(painters & (1u << i)) || !g_refresh[i].fn) continue;
        ue_wrap::ParamFrame f(g_refresh[i].fn);
        if (f.valid()) ue_wrap::Call(d, f);
    }
    return true;
}

std::wstring ReadCoordLogTail(size_t maxChars) {
    void* d = Instance();
    if (!d || g_offCoordCoordLog2Text < 0) return {};
    auto* s = reinterpret_cast<FStringView*>(
        reinterpret_cast<uint8_t*>(d) + g_offCoordCoordLog2Text);
    if (!s->data || s->num <= 1) return {};
    const size_t len = static_cast<size_t>(s->num - 1);  // num includes the NUL
    const size_t take = len > maxChars ? maxChars : len;
    return std::wstring(s->data + (len - take), take);
}

bool CoordLogTailEquals(const std::wstring& expected, size_t maxChars) {
    void* d = Instance();
    if (!d || g_offCoordCoordLog2Text < 0) return expected.empty();
    auto* s = reinterpret_cast<FStringView*>(
        reinterpret_cast<uint8_t*>(d) + g_offCoordCoordLog2Text);
    if (!s->data || s->num <= 1) return expected.empty();
    const size_t len = static_cast<size_t>(s->num - 1);
    const size_t take = len > maxChars ? maxChars : len;
    if (take != expected.size()) return false;
    return std::wmemcmp(s->data + (len - take), expected.data(), take) == 0;
}

bool AppendCoordLog(const std::wstring& suffix) {
    void* d = Instance();
    if (!d || !g_writeToCoordLogFn || suffix.empty()) return false;
    // The coordinate-log writer: the frame's string may point at our buffer for the call's
    // duration, since the blueprint assignment copies the data into the engine-side field with
    // the engine allocator. The blueprint caps the log at 1000 characters itself.
    ue_wrap::ParamFrame f(g_writeToCoordLogFn);
    if (!f.valid()) return false;
    FStringView v{ const_cast<wchar_t*>(suffix.c_str()),
                   static_cast<int32_t>(suffix.size() + 1),
                   static_cast<int32_t>(suffix.size() + 1) };
    if (!f.SetRaw(L"B", &v, sizeof(v))) return false;
    return ue_wrap::Call(d, f);
}

// The desk widget to atlas chain, the desk-half seams. The refiner pane surface lives in
// ue_wrap/desk/comp_pane.

// The atlas widget instance (the desk's widget, liveness-checked). Public as the desk-half
// seam for the comp pane's text-block chain; the desk owns its own field chain.
void* AtlasWidget() {
    void* d = Instance();
    if (!d || g_offWidget < 0) return nullptr;
    void* w = *reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(d) + g_offWidget);
    return (w && R::IsLive(w)) ? w : nullptr;
}

int VirusScreensLeft() {
    void* atlas = AtlasWidget();
    return atlas ? field_io::ArrayPropertyNum(atlas, L"virusBuffer") : -1;
}

// The desk half of the coordinates-panel instance chain: the raw slot value from the atlas,
// the atlas liveness-checked and the widget itself unvalidated; ue_wrap::coords_panel does
// the class validation and caching half.
void* AtlasUiCoordsSlot() {
    void* atlas = AtlasWidget();
    if (!atlas || g_offAtlasUiCoords < 0) return nullptr;
    return *reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(atlas) + g_offAtlasUiCoords);
}

// The desk's azimuth and altitude text repaint verb, dispatched for the coordinates panel's
// committed apply (the desk owns its verb table). Declines silently on an unresolved desk or
// verb.
bool CallUpdateCoordCoords() {
    void* desk = Instance();
    if (!desk || !g_refresh[kRefreshCoordCoords].fn) return false;
    ue_wrap::ParamFrame f(g_refresh[kRefreshCoordCoords].fn);
    if (!f.valid()) return false;
    return ue_wrap::Call(desk, f);
}

// Replay the desk's native unfocus verb, the reset-on-release target. The cursor-opacity
// setter dims to a quarter and never hides, so the correct reset is the game's own unfocus,
// not an invented hide or centre; the mirror calls it when the desk claim releases so the
// cursor reverts to exactly the native unoccupied look.
bool CallIntComsUnfocused() {
    void* desk = Instance();
    if (!desk || !g_intComsUnfocusedFn) return false;
    ue_wrap::ParamFrame f(g_intComsUnfocusedFn);
    if (!f.valid()) return false;
    ue_wrap::Call(desk, f);
    return true;
}

}  // namespace ue_wrap::console_desk
