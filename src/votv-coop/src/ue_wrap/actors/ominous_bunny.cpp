// ue_wrap/actors/ominous_bunny.cpp -- see ue_wrap/actors/ominous_bunny.h.

#include "ue_wrap/actors/ominous_bunny.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/component_calls.h"
#include "ue_wrap/core/field_io.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/engine/engine.h"

#include <cstring>

namespace ue_wrap::ominous_bunny {
namespace {

namespace R = ue_wrap::reflection;

constexpr const wchar_t* kBunnyClass = L"ominousBunny_C";
constexpr const wchar_t* kEggClass   = L"prop_easteregg_bunnyOwn_C";
R::BoolOffset g_spawned{L"spawnedEggs"};
R::BoolOffset g_collected{L"collectedEggs"};
R::BoolOffset g_active{L"active"};
R::BoolOffset g_done{L"done"};
R::BoolOffset g_hidden{L"bHidden"};
R::InstanceOffset g_subtitles{L"widget_subtitles"};
R::InstanceOffset g_talk[kTalks] = {
    R::InstanceOffset{L"talkObject_start"},    R::InstanceOffset{L"talkObject_repeat"},
    R::InstanceOffset{L"talkObject_nogive"},   R::InstanceOffset{L"talkObject_gotReply"},
    R::InstanceOffset{L"talkObject_existsReply"}, R::InstanceOffset{L"talkObject_eggsCollected"}};

bool Live(void* o) { return o && R::IsLive(o) && !R::NameStartsWith(R::NameOf(o), L"Default__"); }

std::vector<void*> LiveOf(const wchar_t* name) {
    std::vector<void*> out;
    object_index::DrainAll();
    if (void* const cls = object_index::ClassByName(name))
        object_index::ForEachInstanceOfKind(
            cls, [](void* ctx, void* o, int32_t) { static_cast<std::vector<void*>*>(ctx)->push_back(o); }, &out);
    std::erase_if(out, [](void* o) { return !Live(o); });
    return out;
}

bool IsA(void* actor, const wchar_t* name) {
    void* cls = actor ? object_index::ClassByName(name) : nullptr;
    return cls && R::IsDescendantOfAny(R::ClassOf(actor), &cls, 1);
}

bool ReadBool(void* obj, R::BoolOffset& prop) {
    int32_t off = -1;
    uint8_t mask = 0;
    return obj && prop.Of(obj, off, mask) && (static_cast<const uint8_t*>(obj)[off] & mask) != 0;
}

bool WriteBool(void* obj, R::BoolOffset& prop, bool v) {
    int32_t off = -1;
    uint8_t mask = 0;
    if (!obj || !prop.Of(obj, off, mask)) return false;
    uint8_t& b = static_cast<uint8_t*>(obj)[off];
    b = static_cast<uint8_t>(v ? (b | mask) : (b & ~mask));
    return true;
}

void* ReadObject(void* obj, R::InstanceOffset& prop) {
    const int32_t off = obj ? prop.Of(obj) : -1;
    void* v = nullptr;
    if (off >= 0) std::memcpy(&v, static_cast<const uint8_t*>(obj) + off, sizeof(v));
    return v && R::IsLive(v) ? v : nullptr;
}

bool CallWithBool(void* obj, const wchar_t* verb, const wchar_t* param, bool v) {
    void* const fn = obj ? R::FindDispatchFunctionCached(R::ClassOf(obj), verb) : nullptr;
    ParamFrame f(fn);
    return fn && f.valid() && f.Set<uint8_t>(param, v ? 1 : 0) && Call(obj, f);
}

}  // namespace

std::vector<void*> Bunnies() { return LiveOf(kBunnyClass); }
bool IsBunny(void* actor) { return IsA(actor, kBunnyClass); }
bool IsEgg(void* actor) { return IsA(actor, kEggClass); }

void* Zone() {
    const std::vector<void*> zones = LiveOf(L"easterZone_C");
    return zones.empty() ? nullptr : zones.front();
}

bool SpawnedEggs(void* bunny) { return ReadBool(bunny, g_spawned); }
bool CollectedEggs(void* bunny) { return ReadBool(bunny, g_collected); }
int RequiredEggs(void* bunny) { return bunny ? field_io::ArrayPropertyNum(bunny, L"requiredEggs") : -1; }

bool WriteFlags(void* bunny, bool spawnedEggs, bool collectedEggs) {
    const bool a = WriteBool(bunny, g_spawned, spawnedEggs);
    return WriteBool(bunny, g_collected, collectedEggs) && a;
}

void* TalkOf(void* bunny, Talk t) { return ReadObject(bunny, g_talk[static_cast<int>(t)]); }
bool TalkActive(void* bunny, Talk t) { return ReadBool(TalkOf(bunny, t), g_active); }
bool TalkDone(void* bunny, Talk t) { return ReadBool(TalkOf(bunny, t), g_done); }

void ShowTalk(void* bunny, Talk t, bool shown) {
    void* const hint = TalkOf(bunny, t);
    if (!hint) return;
    CallWithBool(hint, L"SetActive", L"active", shown);
    engine::SetActorHiddenInGame(hint, !shown);
}

void StartTalk(void* bunny, Talk t) { CallWithBool(TalkOf(bunny, t), L"startTalking", L"skip", false); }

void StopTalk(void* bunny, Talk t) {
    if (void* const subtitles = ReadObject(TalkOf(bunny, t), g_subtitles))
        component_calls::CallParamlessNamed(subtitles, L"stopTalking");
}

bool Hidden(void* actor) { return ReadBool(actor, g_hidden); }

}  // namespace ue_wrap::ominous_bunny
