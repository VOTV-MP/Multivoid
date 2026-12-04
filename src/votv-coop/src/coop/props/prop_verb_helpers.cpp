// coop/props/prop_verb_helpers.cpp -- the reflection helpers the prop verb lane's families share (prop_verb_internal.h):
// a property by name as a pointer into the prop, a component's state, a parameterless call, a sound, a watched call's
// parameters, a class's live instances from the object index. Each reads the class by name at the call; a family that
// reads the same field every frame keeps an offset of its own. Game thread.

#include "prop_verb_internal.h"  // co-located private header

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/engine.h"

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace coop::prop_verb_sync::internal {
namespace {

namespace R = ue_wrap::reflection;
namespace E = ue_wrap::engine;

template <class T>
T* FieldAt(void* o, const wchar_t* name) {
    const int32_t off = o && R::IsLive(o) ? R::FindPropertyOffset(R::ClassOf(o), name) : -1;
    return off >= 0 ? reinterpret_cast<T*>(static_cast<char*>(o) + off) : nullptr;
}

bool CallBool(void* c, const wchar_t* fn) {
    ue_wrap::ParamFrame f(c ? R::FindDispatchFunctionCached(R::ClassOf(c), fn) : nullptr);
    return f.valid() && ue_wrap::Call(c, f) && f.Get<bool>(L"ReturnValue");
}

// A sound asset by name (a cue, else a wave), found once and kept.
void* SoundAsset(const wchar_t* name) {
    static std::unordered_map<std::wstring, void*> cache;
    const auto it = cache.find(name);
    if (it != cache.end() && it->second && R::IsLive(it->second)) return it->second;
    void* found = nullptr;
    for (const wchar_t* cls : {L"SoundCue", L"SoundWave"}) {
        for (void* o : R::FindObjectsByClass(cls))
            if (o && R::IsLive(o) && R::NameEquals(R::NameOf(o), name)) {
                found = o;
                break;
            }
        if (found) break;
    }
    cache[name] = found;
    return found;
}

}  // namespace

bool IsKind(void* o, const wchar_t* cls) {
    if (!o || !R::IsLive(o)) return false;
    for (void* c = R::ClassOf(o); c; c = R::SuperStructOf(c))
        if (R::NameEquals(R::NameOf(c), cls)) return true;
    return false;
}

bool* BoolAt(void* o, const wchar_t* name) { return FieldAt<bool>(o, name); }
int32_t* IntAt(void* o, const wchar_t* name) { return FieldAt<int32_t>(o, name); }
float* FloatAt(void* o, const wchar_t* name) { return FieldAt<float>(o, name); }
uint8_t* ByteAt(void* o, const wchar_t* name) { return FieldAt<uint8_t>(o, name); }
bool GetBool(void* o, const wchar_t* name) {
    const bool* const b = BoolAt(o, name);
    return b && *b;
}

bool PropNameIs(void* o, const wchar_t* want) {
    static R::InstanceOffset s_name(L"name");
    const int32_t off = o && R::IsLive(o) ? s_name.Of(o) : -1;
    return off >= 0 && R::ToString(*reinterpret_cast<const R::FName*>(static_cast<const char*>(o) + off)) == want;
}

void Run0(void* o, const wchar_t* fn) {
    ue_wrap::ParamFrame f(o && R::IsLive(o) ? R::FindDispatchFunctionCached(R::ClassOf(o), fn) : nullptr);
    if (f.valid()) ue_wrap::Call(o, f);
}

void* Comp(void* o, const wchar_t* name) {
    void* const* const c = FieldAt<void*>(o, name);
    return c && *c && R::IsLive(*c) ? *c : nullptr;
}
bool CompActive(void* o, const wchar_t* name) { return CallBool(Comp(o, name), L"IsActive"); }
bool CompVisible(void* o, const wchar_t* name) { return CallBool(Comp(o, name), L"IsVisible"); }
void SetVisible(void* o, const wchar_t* name, bool v) {
    void* const c = Comp(o, name);
    ue_wrap::ParamFrame f(c ? R::FindDispatchFunctionCached(R::ClassOf(c), L"SetVisibility") : nullptr);
    if (f.valid() && f.Set<bool>(L"bNewVisibility", v) && f.Set<bool>(L"bPropagateToChildren", true)) ue_wrap::Call(c, f);
}

void Sound(void* o, const wchar_t* name, bool on) {
    void* const c = Comp(o, name);
    ue_wrap::ParamFrame f(c ? R::FindDispatchFunctionCached(R::ClassOf(c), on ? L"Activate" : L"Deactivate") : nullptr);
    if (!f.valid()) return;
    if (on) f.Set<bool>(L"bReset", true);
    ue_wrap::Call(c, f);
}

void PlayAt(void* o, const wchar_t* sound) {
    void* const snd = SoundAsset(sound);
    ue_wrap::FVector at{};
    if (snd && E::TryGetActorLocation(o, at)) E::PlaySoundAtLocation(o, snd, at, nullptr);
}

uint8_t ActionOf(const ue_wrap::script_gate::Call& c) {
    static R::ParamOffset s_action(L"action");
    const int32_t off = c.function && c.locals ? s_action.Of(c.function) : -1;
    return off >= 0 ? static_cast<uint8_t>(c.locals[off]) : 0;
}
void* ObjectParam(const ue_wrap::script_gate::Call& c, const wchar_t* name) {
    const int32_t off = c.function && c.locals ? R::FindPropertyOffset(c.function, name) : -1;
    return off >= 0 ? *reinterpret_cast<void* const*>(c.locals + off) : nullptr;
}

void InstallWatches(const Watch* w, size_t n, const wchar_t* family) {
    for (size_t i = 0; i < n; ++i)
        if (!ue_wrap::script_gate::WatchName(*w[i].row, w[i].tag, w[i].pre, w[i].post))
            UE_LOGE("prop_verb: %ls: the watch on %ls.%ls was refused", family, w[i].row->Class(), w[i].row->Name());
}

bool SettleWatches(const Watch* w, size_t n, const wchar_t* family) {
    ue_wrap::script_gate::ResolvePendingNames();
    bool live = true;
    for (size_t i = 0; i < n; ++i) {
        if (!ue_wrap::script_gate::NameWatchSettled(*w[i].row, w[i].tag)) return false;
        live = live && ue_wrap::script_gate::NameWatchLive(*w[i].row, w[i].tag);
    }
    if (live) UE_LOGI("prop_verb: the watches on %ls are live", family);
    else UE_LOGE("prop_verb: a watch of %ls is dead -- its verbs are each machine's own", family);
    return true;
}

std::vector<void*>& InstancesOf(const wchar_t* cls, bool kind, std::vector<void*>& out) {
    out.clear();
    void* const c = ue_wrap::object_index::IsSeeded() ? ue_wrap::object_index::ClassByName(cls) : nullptr;
    if (!c) return out;
    const auto add = [](void* ctx, void* obj, int32_t) { static_cast<std::vector<void*>*>(ctx)->push_back(obj); };
    if (!kind) {
        ue_wrap::object_index::ForEachInstance(c, add, &out);
        return out;
    }
    static void* s_base;
    s_base = c;
    std::vector<void*> classes;
    ue_wrap::object_index::ForEachClass(
        [](void* ctx, void* k, void*) {
            if (R::IsDescendantOfAny(k, &s_base, 1, 16)) static_cast<std::vector<void*>*>(ctx)->push_back(k);
        },
        &classes);
    for (void* k : classes) ue_wrap::object_index::ForEachInstance(k, add, &out);
    return out;
}

}  // namespace coop::prop_verb_sync::internal
