// ue_wrap/desk/comp_pane.cpp -- see ue_wrap/desk/comp_pane.h.

#include "ue_wrap/desk/comp_pane.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/class_ready.h"
#include "ue_wrap/core/component_calls.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/desk/console_desk.h"

#include <cstdint>
#include <cstdio>

namespace ue_wrap::comp_pane {
namespace {

namespace R = ue_wrap::reflection;

// The desk class's own, set when the group is ready and dropped when any of its classes is unlisted (class_ready). The 4 comp
// field offsets are the REQUIRED set: a listing without them is refused. Everything else resolves beside them with per-function
// null guards: members of the desk class, and the two cue assets, which are instances and read on the first use.
int32_t g_offCompProgress = -1;        // comp_progress (float, 0..100)
int32_t g_offCompData0 = -1;           // comp_data_0 (Fstruct_signalDataDynamic 0x70)
int32_t g_offCompDownloading = -1;     // comp_downloading (float; B\s readout)
int32_t g_offCompIsDecodeActive = -1;  // comp_isDecodeActive (bool; the decode latch)
// Opportunistic:
int32_t g_offCueWorking = -1;          // desk.computerWorking_Cue (UAudioComponent*)
int32_t g_offCueProg = -1;             // desk.prog
int32_t g_offCueDone = -1;             // desk.Done
void* g_updCompFn = nullptr;           // updComp(bool Condition)
void* g_compStartFn = nullptr;         // comp_start(float startPorgressFrom, bool& succ)
void* g_soundCueCls = nullptr;         // SoundCue, SoundWave: the classes the cue assets are instances of
void* g_soundWaveCls = nullptr;
void* g_sndWorking = nullptr;          // SoundCue 'computerWorking_Cue' (the loop)
void* g_sndWorkingEnd = nullptr;       // SoundCue 'computerWorking_end' (the wind-down)

class_ready::Group* g_group = nullptr;

bool OnReady(void*, void* const* classes) {
    void* const deskCls = classes[0];
    g_soundCueCls = classes[1];
    g_soundWaveCls = classes[2];
    g_offCompProgress = R::FindPropertyOffset(deskCls, L"comp_progress");
    g_offCompData0 = R::FindPropertyOffset(deskCls, L"comp_data_0");
    g_offCompDownloading = R::FindPropertyOffset(deskCls, L"comp_downloading");
    g_offCompIsDecodeActive = R::FindPropertyOffset(deskCls, L"comp_isDecodeActive");
    g_offCueWorking = R::FindPropertyOffset(deskCls, L"computerWorking_Cue");
    g_offCueProg = R::FindPropertyOffset(deskCls, L"prog");
    g_offCueDone = R::FindPropertyOffset(deskCls, L"Done");
    g_updCompFn = R::FindFunction(deskCls, L"updComp");
    g_compStartFn = R::FindFunction(deskCls, kCompStart);
    if (g_offCompProgress >= 0 && g_offCompData0 >= 0 && g_offCompDownloading >= 0 && g_offCompIsDecodeActive >= 0) {
        UE_LOGI("comp_pane: resolved -- prog/data/dl/act=0x%X/0x%X/0x%X/0x%X, updComp=%s cues=%s/%s/%s",
                g_offCompProgress, g_offCompData0, g_offCompDownloading, g_offCompIsDecodeActive,
                g_updCompFn ? "yes" : "NO",
                g_offCueWorking >= 0 ? "yes" : "NO",
                g_offCueProg >= 0 ? "yes" : "NO",
                g_offCueDone >= 0 ? "yes" : "NO");
        return true;
    }
    UE_LOGW("comp_pane: a required desk member is missing (prog/data/dl/act=%d/%d/%d/%d)",
            g_offCompProgress, g_offCompData0, g_offCompDownloading, g_offCompIsDecodeActive);
    return false;
}

void OnGone(void*) {
    g_offCompProgress = g_offCompData0 = g_offCompDownloading = g_offCompIsDecodeActive = -1;
    g_offCueWorking = g_offCueProg = g_offCueDone = -1;
    g_updCompFn = g_compStartFn = nullptr;
    g_soundCueCls = g_soundWaveCls = g_sndWorking = g_sndWorkingEnd = nullptr;
}

// Whether the desk class is resolved; the first call makes the group.
bool Ready() {
    if (!g_group) {
        static const wchar_t* const kNames[] = {kDeskClass, L"SoundCue", L"SoundWave"};
        g_group = class_ready::Watch(kNames, 3, &OnReady, &OnGone, nullptr);
    }
    return class_ready::IsReady(g_group);
}

// The desk actor (owned by console_desk; one instance cache in the tree).
void* Desk() {
    Ready();
    return ue_wrap::console_desk::Instance();
}

// A cue asset by name, from the index's list of the sound classes' instances: no walk of the object array. The assets share the
// component property's leaf name, so the class filter is the instance list of the class itself. Kept for the listing once
// found; a miss is asked again by the next use.
struct AssetQuery {
    const wchar_t* name;
    void*          found;
};
void OnAssetCandidate(void* ctx, void* obj, int32_t) {
    AssetQuery* const q = static_cast<AssetQuery*>(ctx);
    if (!q->found && R::NameEquals(R::NameOf(obj), q->name)) q->found = obj;
}
void* CueAsset(void*& slot, const wchar_t* name) {
    if (slot) return slot;
    AssetQuery q{name, nullptr};
    if (g_soundCueCls) object_index::ForEachInstance(g_soundCueCls, &OnAssetCandidate, &q);
    if (!q.found && g_soundWaveCls) object_index::ForEachInstance(g_soundWaveCls, &OnAssetCandidate, &q);
    slot = q.found;
    return slot;
}

template <class T>
T* OffPtr(void* obj, int32_t off) {
    return reinterpret_cast<T*>(reinterpret_cast<uint8_t*>(obj) + off);
}

// The atlas's text blocks, from the atlas widget in hand: its class is loaded by construction, so
// nothing waits on the widget class by name.
R::InstanceOffset g_textCompProgress{L"text_comp_progress"};  // atlas (UTextBlock*)
R::InstanceOffset g_textCompProcess{L"text_comp_process"};    // atlas (UTextBlock*)

void* AtlasTextBlock(R::InstanceOffset& field) {
    void* atlas = ue_wrap::console_desk::AtlasWidget();
    const int32_t off = field.Of(atlas);
    if (off < 0) return nullptr;
    void* tb = *reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(atlas) + off);
    return (tb && R::IsLive(tb)) ? tb : nullptr;
}

void* DeskAudioComponent(int32_t off) {
    void* d = ue_wrap::console_desk::Instance();
    if (!d || off < 0) return nullptr;
    void* c = *reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(d) + off);
    return (c && R::IsLive(c)) ? c : nullptr;
}

}  // namespace

bool ReadCompScalars(CompScalars& out) { return ReadCompScalars(Desk(), out); }

bool ReadCompScalars(void* d, CompScalars& out) {
    Ready();
    if (!d || !Ready()) return false;
    out.progress = *OffPtr<float>(d, g_offCompProgress);
    out.downloading = *OffPtr<float>(d, g_offCompDownloading);
    out.decodeActive = *OffPtr<bool>(d, g_offCompIsDecodeActive);
    return true;
}

bool WriteCompScalars(float progress, float downloading) {
    void* d = Desk();
    if (!d || !Ready()) return false;
    *OffPtr<float>(d, g_offCompProgress) = progress;
    *OffPtr<float>(d, g_offCompDownloading) = downloading;
    return true;
}

void* CompDataPtr() { return CompDataPtr(Desk()); }

void* CompDataPtr(void* d) {
    Ready();
    if (!d || g_offCompData0 < 0) return nullptr;
    return reinterpret_cast<uint8_t*>(d) + g_offCompData0;
}

bool UnlatchDecode() {
    void* d = Desk();
    if (!d || !Ready()) return false;
    bool* flag = OffPtr<bool>(d, g_offCompIsDecodeActive);
    if (!*flag) return true;  // not latched: nothing to do
    *flag = false;
    CompCueStop();
    PaintCompProcess(L"idle");
    return true;
}

bool WriteStartFailed(const script_gate::Call& c) {
    static R::ParamOffset s_succ{L"succ"};
    const int32_t off = s_succ.Of(c.function);
    uint8_t* succ = off >= 0 ? script_gate::OutParamPtr(c, off) : nullptr;
    if (!succ) return false;
    *succ = 0;
    return true;
}

bool ReadStartFrom(const script_gate::Call& c, float& out) {
    static R::ParamOffset s_from{L"startPorgressFrom"};  // the game's spelling
    const int32_t off = s_from.Of(c.function);
    if (off < 0 || !c.locals) return false;
    out = *reinterpret_cast<const float*>(c.locals + off);
    return true;
}

bool CallStart(float from, bool& succ) {
    void* d = Desk();
    if (!d || !g_compStartFn) return false;
    ue_wrap::ParamFrame f(g_compStartFn);
    if (!f.valid() || !f.Set<float>(L"startPorgressFrom", from) || !ue_wrap::Call(d, f)) return false;
    succ = f.Get<bool>(L"succ");
    return true;
}

bool UpdComp(bool hasData) {
    void* d = Desk();
    if (!d || !g_updCompFn) return false;
    ue_wrap::ParamFrame f(g_updCompFn);
    if (!f.valid()) return false;
    f.Set<bool>(L"Condition", hasData);
    return ue_wrap::Call(d, f);
}

bool PaintCompProgress(float progress) {
    Ready();
    void* tb = AtlasTextBlock(g_textCompProgress);
    if (!tb) return false;
    // The native paint: Conv_FloatToText(min 3 integral / 3,3 fractional) + "%".
    wchar_t buf[24];
    swprintf(buf, 24, L"%07.3f%%", progress);
    return ue_wrap::component_calls::SetText(tb, buf);
}

bool PaintCompProcess(const wchar_t* text) {
    Ready();
    void* tb = AtlasTextBlock(g_textCompProcess);
    if (!tb) return false;
    return ue_wrap::component_calls::SetText(tb, text);
}

bool CompCueStart() {
    Ready();
    void* c = DeskAudioComponent(g_offCueWorking);
    if (!c) return false;
    if (void* const loop = CueAsset(g_sndWorking, L"computerWorking_Cue")) ue_wrap::component_calls::SetSound(c, loop);
    return ue_wrap::component_calls::Activate(c);
}

bool CompCueStop() {
    Ready();
    void* c = DeskAudioComponent(g_offCueWorking);
    if (!c) return false;
    void* const windDown = CueAsset(g_sndWorkingEnd, L"computerWorking_end");
    if (!windDown) return false;  // never Activate the LOOP as a stop
    if (!ue_wrap::component_calls::SetSound(c, windDown)) return false;
    return ue_wrap::component_calls::Activate(c);
}

bool CompBeepDone(bool maxed) {
    Ready();
    void* c = DeskAudioComponent(maxed ? g_offCueDone : g_offCueProg);
    if (!c) return false;
    return ue_wrap::component_calls::Activate(c);
}

}  // namespace ue_wrap::comp_pane
