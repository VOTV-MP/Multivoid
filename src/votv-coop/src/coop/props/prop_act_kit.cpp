// coop/props/prop_act_kit.cpp -- see prop_act_kit.h (co-located private header).

#include "prop_act_kit.h"  // co-located private header

#include "coop/props/prop_act_port_dev.h"   // the asks and answers it counts

#include "coop/element/registry.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/props/prop_act_request.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_audio.h"
#include "ue_wrap/world/world_singleton.h"

#include <cstring>
#include <string>
#include <unordered_map>

namespace coop::prop_act_kit {
namespace {

namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace N  = coop::net;
namespace RQ = coop::prop_act_request;

template <class T>
T* FieldAt(void* o, const wchar_t* name) {
    const int32_t off = o && R::IsLive(o) ? R::FindPropertyOffset(R::ClassOf(o), name) : -1;
    return off >= 0 ? reinterpret_cast<T*>(static_cast<char*>(o) + off) : nullptr;
}

bool CallBool(void* c, const wchar_t* fn) {
    ue_wrap::ParamFrame f(c ? R::FindDispatchFunctionCached(R::ClassOf(c), fn) : nullptr);
    return f.valid() && ue_wrap::Call(c, f) && f.Get<bool>(L"ReturnValue");
}

// A sound asset by name (a cue, else a wave), found once and kept: a sound is played at a verb, never on a timed path.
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

dev::Seen g_seen;
bool g_hostRun = false;

}  // namespace

HostRunScope::HostRunScope() : outer(g_hostRun) { g_hostRun = true; }
HostRunScope::~HostRunScope() { g_hostRun = outer; }
bool InHostRun() { return g_hostRun; }

void OnReply(uint32_t eid, const coop::prop_act_families::Verb&, bool granted) {
    ++g_seen.replies;
    if (granted) ++g_seen.granted;
    g_seen.lastEid = eid;
}
namespace dev {
Seen Read() { return g_seen; }
void NoteAsked() { ++g_seen.asked; }
}  // namespace dev

bool IsKind(void* o, const wchar_t* cls) {
    if (!o || !R::IsLive(o)) return false;
    for (void* c = R::ClassOf(o); c; c = R::SuperStructOf(c))
        if (R::NameEquals(R::NameOf(c), cls)) return true;
    return false;
}

int KindIndex(void* o, const wchar_t* const* classes) {
    for (int i = 0; classes && classes[i]; ++i)
        if (IsKind(o, classes[i])) return i;
    return -1;
}

int32_t* IntAt(void* o, const wchar_t* name) { return FieldAt<int32_t>(o, name); }
float* FloatAt(void* o, const wchar_t* name) { return FieldAt<float>(o, name); }
uint8_t* ByteAt(void* o, const wchar_t* name) { return FieldAt<uint8_t>(o, name); }
bool HasBool(void* o, const wchar_t* name) {
    int32_t off = -1;
    uint8_t mask = 0;
    return o && R::IsLive(o) && R::FindBoolProperty(R::ClassOf(o), name, off, mask) && off >= 0;
}
bool GetBool(void* o, const wchar_t* name) {
    int32_t off = -1;
    uint8_t mask = 0;
    if (!o || !R::IsLive(o) || !R::FindBoolProperty(R::ClassOf(o), name, off, mask) || off < 0) return false;
    return (static_cast<const uint8_t*>(o)[off] & mask) != 0;
}
void SetBool(void* o, const wchar_t* name, bool v) {
    int32_t off = -1;
    uint8_t mask = 0;
    if (!o || !R::IsLive(o) || !R::FindBoolProperty(R::ClassOf(o), name, off, mask) || off < 0) return;
    uint8_t& b = static_cast<uint8_t*>(o)[off];
    b = v ? static_cast<uint8_t>(b | mask) : static_cast<uint8_t>(b & ~mask);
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

void Play2D(void* ctx, const wchar_t* sound, float volume, float pitch) {
    if (void* const snd = SoundAsset(sound)) E::PlaySound2D(ctx, snd, volume, pitch, 0.f, false);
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

void* SpawnRow(const wchar_t* row, const ue_wrap::FVector& at) {
    void* const gamemode = ue_wrap::world_singleton::Gamemode();
    void* const fn = gamemode ? R::FindFunction(R::ClassOf(gamemode), L"spawnPropThroughGamemode") : nullptr;
    ue_wrap::ParamFrame f(fn);
    const R::FName name = ue_wrap::fname_utils::StringToFName(row);
    const ue_wrap::FTransform xform = ue_wrap::MakeTransform(at);
    if (!f.valid() || !f.SetRaw(L"prop", &name, sizeof(name)) || !f.SetRaw(L"InputPin", &xform, sizeof(xform)) ||
        !f.Set<int32_t>(L"Amount", 1) || !ue_wrap::Call(gamemode, f))
        return nullptr;
    return f.Get<void*>(L"actor ");
}

void* BodyOf(uint8_t slot) {
    coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(slot);
    return rp && rp->valid() ? rp->GetActor() : nullptr;
}

N::Session* Linked() { return RQ::internal::LinkedSession(); }
bool IsHost() {
    N::Session* const s = Linked();
    return s && s->role() == N::Role::Host;
}
bool IsClient() {
    N::Session* const s = Linked();
    return s && s->role() == N::Role::Client;
}

bool Ask(void* target, coop::element::ElementType type, N::PropActFamily family, uint8_t op, const void* arg, size_t argLen) {
    coop::element::ElementId eid = coop::element::kInvalidId;
    if (!target || argLen > N::kPropActVerbBytes - 1 || !coop::prop_act_families::SharedTarget(target, type, eid)) return false;
    RQ::Pending p;
    p.eid = static_cast<uint32_t>(eid);
    p.row = RQ::kFamily;
    p.target.Set(target);
    std::memset(p.verb, 0, sizeof(p.verb));
    p.verb[0] = static_cast<char>(op);
    if (arg && argLen) std::memcpy(p.verb + 1, arg, argLen);
    const bool ok = RQ::Ask(p, family);
    if (ok) dev::NoteAsked();
    return ok;
}

bool ZeroFrom(const coop::prop_act_families::Verb& v, size_t from) {
    for (size_t i = from; i < sizeof(v); ++i)
        if (v[i] != 0) return false;
    return true;
}

void Pack(const Kv& kv, uint8_t* buf, uint8_t& len) {
    buf[0] = kv.kind;
    buf[1] = kv.flags;
    std::memcpy(buf + 2, &kv.value, sizeof(kv.value));
    len = kKvLen;
}

bool Unpack(const uint8_t* buf, uint8_t len, Kv& kv) {
    if (!buf || len != kKvLen) return false;
    kv.kind = buf[0];
    kv.flags = buf[1];
    std::memcpy(&kv.value, buf + 2, sizeof(kv.value));
    return true;
}

uint64_t Signature(const uint8_t* buf, uint8_t len, bool flagsOnly) {
    Kv kv;
    if (!Unpack(buf, len, kv)) return 0;
    return (static_cast<uint64_t>(kv.kind) << 40) | (static_cast<uint64_t>(kv.flags) << 32) |
           (flagsOnly ? 0u : static_cast<uint32_t>(kv.value));
}

}  // namespace coop::prop_act_kit
