// coop/world/event_box_twin.cpp -- see coop/world/event_box_twin.h.

#include "coop/world/event_box_twin.h"

#include "coop/net/session.h"
#include "coop/session/save_replay_watch.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/field_io.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/world/world_instances.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/engine/engine_attach.h"
#include "ue_wrap/world/economy.h"
#include "ue_wrap/world/world_singleton.h"

#include <windows.h>

#include <algorithm>
#include <cstdint>
#include <cstring>

namespace coop::event_box_twin {
namespace {

namespace R  = ue_wrap::reflection;

constexpr uint64_t kLookMs = 1000;
constexpr int32_t kWalkIns = 1;   // the map gives each box one
constexpr uint8_t kNoCollision = 0, kQueryOnly = 1;

struct Twin {
    const wchar_t* activator;
    const wchar_t* box;
    const wchar_t* target;   // the key of the trigger the map gives the box
};
constexpr Twin kTwins[] = {
    {L"trigger_TBAc_bigmRoar", L"TB_event_bigmRoar", L"u5zwvO3MTCSE2eo6sz4qbg"},
    {L"trigger_TBAc_paperGray", L"TB_event_paperGray", L"No84jkzBg0iM-D0_evM6xQ"},
};

R::InstanceOffset g_activatorBox{L"triggerBox"};
R::InstanceOffset g_boxTargets{L"objects_keys"};
R::InstanceOffset g_boxLeft{L"n"};
R::InstanceOffset g_boxVolume{L"Box"};
R::BoolOffset g_boxActive{L"isActive"};

struct NameArray {
    R::FName* data;
    int32_t num;
    int32_t max;
};

// A box's state that a load writes: the walk-ins left, whether it is armed, and the key of its target.
struct State {
    int32_t left = 0;
    bool armed = false;
    R::FName target{};
};

uint8_t* At(void* obj, R::InstanceOffset& field) {
    const int32_t off = obj ? field.Of(obj) : -1;
    return off < 0 ? nullptr : static_cast<uint8_t*>(obj) + off;
}

R::FName* Target(void* box) {
    auto* const keys = reinterpret_cast<NameArray*>(At(box, g_boxTargets));
    return keys && keys->num == 1 ? keys->data : nullptr;
}

bool Read(void* box, State& out) {
    int32_t byte = -1;
    uint8_t mask = 0;
    const R::FName* target = Target(box);
    const uint8_t* left = At(box, g_boxLeft);
    if (!target || !left || !g_boxActive.Of(box, byte, mask)) return false;
    std::memcpy(&out.left, left, sizeof(out.left));
    out.armed = (static_cast<uint8_t*>(box)[byte] & mask) != 0;
    out.target = *target;
    return true;
}

// The box's own channels follow whether it is armed; one with no walk-in left is closed, as the game's load does it.
void Write(void* box, const State& s) {
    int32_t byte = -1;
    uint8_t mask = 0;
    R::FName* target = Target(box);
    uint8_t* left = At(box, g_boxLeft);
    if (!target || !left || !g_boxActive.Of(box, byte, mask)) return;
    std::memcpy(left, &s.left, sizeof(s.left));
    uint8_t& flags = static_cast<uint8_t*>(box)[byte];
    flags = static_cast<uint8_t>(s.armed ? flags | mask : flags & ~mask);
    *target = s.target;
    void* volume = nullptr;
    if (const uint8_t* v = At(box, g_boxVolume)) std::memcpy(&volume, v, sizeof(volume));
    if (volume && R::IsLive(volume)) {
        if (s.left <= 0) ue_wrap::engine::SetComponentCollisionEnabled(volume, kNoCollision);
        else if (ue_wrap::engine::GetComponentCollisionEnabled(volume) == kNoCollision)
            ue_wrap::engine::SetComponentCollisionEnabled(volume, kQueryOnly);
    }
    // processKeys finds what the box fires by the key of its target.
    for (const wchar_t* name : {L"processKeys", L"setColls"}) {
        void* const fn = R::FindDispatchFunctionCached(R::ClassOf(box), name);
        ue_wrap::ParamFrame frame(fn);
        if (!fn || !frame.valid() || !ue_wrap::Call(box, frame)) UE_LOGE("event_box_twin: %ls did not run", name);
    }
}

// The loaded object of `cls` whose name is `name`, or begins with it.
void* FindNamed(const wchar_t* className, const wchar_t* name) {
    struct Find {
        const wchar_t* name;
        void* found;
    } find{name, nullptr};
    ue_wrap::world_instances::ForEach(className, [](void* ctx, void* obj) {
        auto* f = static_cast<Find*>(ctx);
        if (!f->found && R::NameStartsWith(R::NameOf(obj), f->name)) f->found = obj;
    }, &find);
    return find.found;
}

// A box is only ever armed, and its walk-ins only go down, so of two states of one target the later has the more of both.
void Join(State& to, const State& from) {
    to.armed = to.armed || from.armed;
    to.left = (std::min)(to.left, from.left);
}

// Joins to `out` what the save keeps for the target `target`: two rows can name one, in a save made after a mixed load.
void JoinSaved(const wchar_t* target, State& out) {
    void* const save = ue_wrap::economy::SaveSlotPtr();
    if (!save) return;
    void* const row = R::PropertyArrayInnerStruct(R::ClassOf(save), L"triggers");
    const int32_t at = R::FindPropertyOffset(R::ClassOf(save), L"triggers");
    if (!row || at < 0) return;
    const int32_t size = (R::StructSize(row) + 15) & ~15;   // a row holds a transform, so the array steps by 16s
    const int32_t targets = R::FindPropertyOffsetByPrefix(row, L"object_keys_");
    const int32_t armed = R::FindPropertyOffsetByPrefix(row, L"bools_");
    const int32_t left = R::FindPropertyOffsetByPrefix(row, L"ints_");
    if (size <= 0 || targets < 0 || armed < 0 || left < 0) return;
    using ue_wrap::field_io::TArrayView;
    const auto& rows = *reinterpret_cast<const TArrayView*>(static_cast<uint8_t*>(save) + at);
    for (int32_t i = 0; rows.data && i < rows.num; ++i) {
        const uint8_t* const r = rows.data + static_cast<size_t>(i) * size;
        const auto& t = *reinterpret_cast<const NameArray*>(r + targets);
        const auto& a = *reinterpret_cast<const TArrayView*>(r + armed);
        const auto& n = *reinterpret_cast<const TArrayView*>(r + left);
        if (t.num != 1 || a.num != 1 || n.num != 1 || !R::NameEquals(t.data[0], target)) continue;
        State kept;
        kept.armed = a.data[0] != 0;
        std::memcpy(&kept.left, n.data, sizeof(kept.left));
        Join(out, kept);
    }
}

ue_wrap::CachedObjRef g_doneIn;   // the gamemode whose two boxes were looked at

// A load writes both rows into the box it lists first, which need not be the one the key finds for the activators. So each
// target's state is put together from every place that names it: the two boxes and the save.
bool Part(void* const (&boxes)[2]) {
    State now[2];
    if (!Read(boxes[0], now[0]) || !Read(boxes[1], now[1])) return false;
    State own[2];
    for (int i = 0; i < 2; ++i) {
        own[i].left = kWalkIns;
        own[i].target = ue_wrap::fname_utils::StringToFName(kTwins[i].target);
        for (const State& s : now)
            if (R::NameEquals(s.target, kTwins[i].target)) Join(own[i], s);
        JoinSaved(kTwins[i].target, own[i]);
    }
    for (int i = 0; i < 2; ++i) Write(boxes[i], own[i]);
    UE_LOGI("event_box_twin: the two boxes of one key are apart: %ls armed %d left %d, %ls armed %d left %d",
            kTwins[0].box, own[0].armed, own[0].left, kTwins[1].box, own[1].armed, own[1].left);
    return true;
}

}  // namespace

void Tick(coop::net::Session& session) {
    static uint64_t s_next = 0;
    const uint64_t now = ::GetTickCount64();
    if (now < s_next || !session.running()) return;
    s_next = now + kLookMs;
    void* const gamemode = ue_wrap::world_singleton::Gamemode();
    if (!gamemode || g_doneIn.Is(gamemode)) return;
    // A client's world is looked at once its save is loaded; a host's is loaded before the session begins.
    void* world = nullptr;
    if (session.role() != coop::net::Role::Host && !coop::save_replay_watch::ReturnedInThisWorld(&world)) return;
    void* boxes[2];
    uint8_t* ties[2];
    void* tied[2];
    for (int i = 0; i < 2; ++i) {
        boxes[i] = FindNamed(L"trigger_box_N_C", kTwins[i].box);
        ties[i] = At(FindNamed(L"trigger_TBoxActivator_C", kTwins[i].activator), g_activatorBox);
        if (!boxes[i] || !ties[i]) return;
        std::memcpy(&tied[i], ties[i], sizeof(tied[i]));
    }
    if (tied[0] == tied[1]) {
        if (!Part(boxes)) return;
        for (int i = 0; i < 2; ++i) std::memcpy(ties[i], &boxes[i], sizeof(boxes[i]));
    }
    g_doneIn.Set(gamemode);
}

}  // namespace coop::event_box_twin
