// coop/creatures/creature_show_copy.cpp -- see coop/creatures/creature_show_copy.h.

#include "coop/creatures/creature_show_copy.h"

#include "coop/creatures/creature_show_table.h"
#include "coop/creatures/family_prop.h"  // CopyOf, and the prop copies' bind and end
#include "coop/creatures/npc_mirror_brain.h"
#include "coop/dev/omega_red.h"  // [dev] the red arms of the kerfur Omega's copy
#include "coop/dev/show_red.h"  // [dev] the drill: its counter and a red arm
#include "coop/element/element.h"  // ElementId
#include "coop/element/mirror_defer.h"
#include "coop/net/net_clock.h"
#include "coop/net/session.h"
#include "creature_look.h"
#include "npc_mirror_families.h"  // ParkedFamilyOf, the row's look
#include "npc_mirror_omega.h"     // SetUp, which names the kerfur Omega's rows

#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/creature_presenter.h"
#include "ue_wrap/engine/emitter_attach.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_audio.h"
#include "ue_wrap/engine/world_identity.h"

#include <cmath>
#include <cstring>
#include <limits>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace coop::creature_show_copy {
namespace {

namespace N = coop::net;
namespace R = ue_wrap::reflection;
namespace T = coop::creature_show_table;
namespace CP = ue_wrap::creature_presenter;

constexpr size_t kMaxHeldCreatures = 64;
constexpr size_t kMaxHeld = 16;  // states held for one creature
constexpr float kNear = 10000.f;  // 100 m: how far from the copy a show's place may be
constexpr float kFrameSeconds = 1.f / 60.f;

// Why a show that passed the receive check was not played.
enum class Miss : uint8_t {
    NoCopy, NotAMirror, NoLists, Tag, Index, Component, Section, Far, Look, HeldFull, Looping, Failed, Count
};
constexpr const char* kMissName[static_cast<int>(Miss::Count)] = {
    "no copy is bound for an act",      "the actor is no marked mirror of a parked family",
    "the class has no lists",           "the class's lists differ",
    "an index is outside the list or of another kind", "the component is missing or another",
    "the montage has no such section",  "the place is far from the copy",
    "no such look or a value outside its range", "too many states are held",
    "a sound with no place that loops", "the engine's call did not run"};

N::Session* g_session = nullptr;  // taken at Install; game thread
uint32_t g_missed[static_cast<int>(Miss::Count)] = {};
uint32_t g_heldDropped = 0;
std::unordered_set<void*> g_tagSaid;  // classes whose lists differ, each said once

bool g_inApply = false;  // [dev] a show is being played now
uint32_t g_flatPlayed = 0;    // [dev] the sounds with no place played on this guest, and the newest of them
void* g_lastFlat = nullptr;
LookObserver g_lookObserver = nullptr;  // [dev] the drill's
std::unordered_map<uint32_t, uint32_t> g_received;  // [dev] eid -> shows come, while the drill is on
std::unordered_map<uint32_t, uint32_t> g_refused;   // [dev] eid -> shows refused, while the drill is on

// A state waiting for its copy, and when it came.
struct Held {
    N::CreatureShowPayload p;
    uint64_t at;
};
// eid -> the states waiting for its copy, the newest of each place.
std::unordered_map<uint32_t, std::vector<Held>> g_held;

// The looks waiting for a copy, by their place in its family's row, the newest of each. Outside the caps on held
// states, as a row that hides or shows a creature must not be lost to them; the host-allocated ids bound how many there
// are.
struct HeldLooks {
    uint8_t has = 0;  // a bit per place
    N::CreatureShowPayload at[N::kCreatureShowLooks];
    uint64_t since[N::kCreatureShowLooks] = {};  // when each came
};
static_assert(N::kCreatureShowLooks <= 8, "HeldLooks' mask holds a bit per place");
std::unordered_map<uint32_t, HeldLooks> g_heldLooks;

void Refuse(Miss why, const N::CreatureShowPayload& p) {
    if (coop::dev::show_red::DrillOn()) ++g_refused[p.eid];
    const uint32_t n = ++g_missed[static_cast<int>(why)];
    if (n != 1 && n != 2 && n != 4 && n != 8) return;
    UE_LOGW("creature_show: CLIENT eid=%u op=%u not played -- %s (%u so far)", p.eid, static_cast<unsigned>(p.op),
            kMissName[static_cast<int>(why)], n);
}

// The live mirror of the host's creature `eid`, an Npc's or a marked prop's, or null.
void* MirrorActor(uint32_t eid) { return coop::family_prop::CopyOf(static_cast<coop::element::ElementId>(eid)); }

bool IsState(const N::CreatureShowPayload& p) {
    return p.op == N::kCreatureShowMontage || p.op == N::kCreatureShowAudioStop || p.op == N::kCreatureShowLook ||
           (p.op == N::kCreatureShowAudioPlay && (p.flags & N::kCreatureShowLooping) != 0);
}

// Which of a creature's states a message replaces: a montage or a sound, each by its component.
uint32_t PlaceOf(const N::CreatureShowPayload& p) {
    if (p.op == N::kCreatureShowMontage) return 0x10000u | p.component;
    return 0x20000u | p.component;
}

void Unhold(std::vector<Held>& states, uint32_t place) {
    for (auto s = states.begin(); s != states.end(); ++s) {
        if (PlaceOf(s->p) != place) continue;
        states.erase(s);
        return;
    }
}

// MTA's client drops an RPC for an element it lacks (reference/mtasa-blue/Client/mods/deathmatch/logic/rpc/
// CPedRPCs.cpp:250-251), its state rides in the add packet; here a copy binds after its spawn.
void Hold(const N::CreatureShowPayload& p) {
    if (coop::dev::show_red::DropsHeld()) return;
    if (p.op == N::kCreatureShowLook) {
        if (p.section >= N::kCreatureShowLooks) return Refuse(Miss::Look, p);
        if (!g_heldLooks.count(p.eid))
            UE_LOGI("creature_show: CLIENT eid=%u has no bound copy -- its looks wait for the bind", p.eid);
        HeldLooks& looks = g_heldLooks[p.eid];
        looks.at[p.section] = p;
        looks.since[p.section] = coop::net::NowMs();
        looks.has |= static_cast<uint8_t>(1u << p.section);
        return;
    }
    auto it = g_held.find(p.eid);
    if (it == g_held.end()) {
        if (g_held.size() >= kMaxHeldCreatures) {
            ++g_heldDropped;
            Refuse(Miss::HeldFull, p);
            return;
        }
        it = g_held.emplace(p.eid, std::vector<Held>{}).first;
        UE_LOGI("creature_show: CLIENT eid=%u has no bound copy -- its states wait for the bind", p.eid);
    }
    std::vector<Held>& states = it->second;
    Unhold(states, PlaceOf(p));
    if (states.size() >= kMaxHeld) {
        ++g_heldDropped;
        Refuse(Miss::HeldFull, p);
        return;
    }
    states.push_back({p, coop::net::NowMs()});
}

float DistanceSquared(const ue_wrap::FVector& a, const ue_wrap::FVector& b) {
    const float x = a.X - b.X, y = a.Y - b.Y, z = a.Z - b.Z;
    return x * x + y * y + z * z;
}

// The asset at `index` of the lists, of the kind asked; null otherwise.
void* AssetAt(const T::Lists& lists, uint16_t index, T::AssetKind kind) {
    if (index >= lists.assets.size() || lists.assets[index].kind != kind) return nullptr;
    void* const object = lists.assets[index].object;
    return R::IsLive(object) ? object : nullptr;
}

// The live component the mirror holds in the lists' member `index`; null otherwise.
void* ComponentAt(const T::Lists& lists, void* mirror, uint8_t index) {
    if (index >= lists.components.size()) return nullptr;
    void* const component =
        *reinterpret_cast<void**>(static_cast<uint8_t*>(mirror) + lists.components[index].offset);
    return component && R::IsLive(component) ? component : nullptr;
}

// The lists a message names things in: those of the mirror's class, when the host's are alike; null, the refusal said,
// otherwise.
const T::Lists* ListsFor(void* mirror, const N::CreatureShowPayload& p) {
    void* const cls = R::ClassOf(mirror);
    const T::Lists* const lists = T::Of(cls);
    if (!lists) {
        Refuse(Miss::NoLists, p);
        return nullptr;
    }
    if (p.tag != lists->tag) {
        if (g_tagSaid.insert(cls).second)
            UE_LOGW("creature_show: CLIENT the lists of %ls differ from the host's (tag %04x, %04x here) -- what "
                    "names an asset or a component is not played (said once)", R::ToString(R::NameOf(cls)).c_str(),
                    static_cast<unsigned>(p.tag), static_cast<unsigned>(lists->tag));
        Refuse(Miss::Tag, p);
        return nullptr;
    }
    return lists;
}

void ApplyLook(void* mirror, const coop::npc_mirror_brain::Family& family, const N::CreatureShowPayload& p) {
    if (p.section >= family.lookCount) return Refuse(Miss::Look, p);
    const coop::npc_mirror_brain::Look& look = family.looks[p.section];
    // [dev] omega_red=looks or row: the kerfur Omega's copy is written none of its looks but the colour, which has a
    // check of its own before the others'.
    if (coop::dev::omega_red::LooksOff() && family.setUp == &coop::npc_mirror_omega::SetUp &&
        look.kind != coop::npc_mirror_brain::Look::Kind::Hue)
        return;
    if (p.value < look.min || p.value > look.max) return Refuse(Miss::Look, p);
    void* asset = nullptr;
    if (look.kind == coop::npc_mirror_brain::Look::Kind::Asset) {
        const T::Lists* const lists = ListsFor(mirror, p);
        if (!lists) return;
        asset = AssetAt(*lists, static_cast<uint16_t>(p.value), look.asset);
        if (!asset) return Refuse(Miss::Index, p);
    }
    if (g_lookObserver) g_lookObserver(LookPoint::Writing, p.eid, mirror, &look, p.value);
    const bool written = coop::creature_look::Write(mirror, p.eid, family, look, p.value, asset);
    if (g_lookObserver) g_lookObserver(LookPoint::Written, p.eid, mirror, &look, p.value);
    if (!written) Refuse(Miss::Failed, p);
}

// Play `p` on `mirror`. Every index is checked against the mirror's own class before anything is done with it.
void Apply(void* mirror, const N::CreatureShowPayload& p) {
    struct Applying {  // [dev] InApply
        Applying() { g_inApply = true; }
        ~Applying() { g_inApply = false; }
    } const applying;
    const coop::npc_mirror_brain::Family* const family =
        coop::npc_mirror_brain::IsMarkedMirror(mirror)
            ? coop::npc_mirror_brain::ParkedFamilyOf(R::ClassOf(mirror))
            : nullptr;
    if (!family) return Refuse(Miss::NotAMirror, p);
    // Before the lists are asked for: a look that names no asset needs none, so a machine whose lists differ shows it.
    if (p.op == N::kCreatureShowLook) return ApplyLook(mirror, *family, p);
    const T::Lists* const lists = ListsFor(mirror, p);
    if (!lists) return;

    ue_wrap::FVector place{p.place[0], p.place[1], p.place[2]};
    bool ran = false;
    switch (p.op) {
    case N::kCreatureShowSoundAt:
    case N::kCreatureShowEffectAt: {
        ue_wrap::FVector at{};
        if (!ue_wrap::engine::TryGetActorLocation(mirror, at) || DistanceSquared(at, place) > kNear * kNear)
            return Refuse(Miss::Far, p);
        const bool sound = p.op == N::kCreatureShowSoundAt;
        void* const asset = AssetAt(*lists, p.asset, sound ? T::AssetKind::Sound : T::AssetKind::Effect);
        if (!asset) return Refuse(Miss::Index, p);
        if (sound) {
            void* attenuation = nullptr;
            if (p.atten != N::kCreatureShowNone) {
                attenuation = AssetAt(*lists, p.atten, T::AssetKind::Attenuation);
                if (!attenuation) return Refuse(Miss::Index, p);
            }
            ue_wrap::engine::PlaySoundAtLocation(mirror, asset, place, attenuation, p.volume, p.pitch);
            ran = true;
        } else {
            const ue_wrap::FRotator turn{p.turn[0], p.turn[1], p.turn[2]};
            const ue_wrap::FVector scale{p.scale[0], p.scale[1], p.scale[2]};
            ran = CP::SpawnEffectAt(mirror, asset, place, turn, scale) != nullptr;
        }
        break;
    }
    case N::kCreatureShowMontage: {
        void* const montage = AssetAt(*lists, p.asset, T::AssetKind::Montage);
        if (!montage) return Refuse(Miss::Index, p);
        void* const mesh = ComponentAt(*lists, mirror, p.component);
        if (!mesh || !CP::IsMeshComponent(mesh)) return Refuse(Miss::Component, p);
        R::FName section{};
        if (p.section != N::kCreatureShowNone) {
            if (p.section >= CP::MontageSections(montage)) return Refuse(Miss::Section, p);
            section = CP::MontageSectionName(montage, p.section);
        }
        ran = CP::PlayMontage(mesh, montage, p.pitch, p.position, section);
        break;
    }
    case N::kCreatureShowAudioPlay:
    case N::kCreatureShowAudioStop: {
        void* const audio = ComponentAt(*lists, mirror, p.component);
        if (!audio || !CP::IsAudioComponent(audio)) return Refuse(Miss::Component, p);
        if (p.op == N::kCreatureShowAudioStop) {
            ran = CP::StopAudio(audio);
            break;
        }
        void* sound = nullptr;
        if (p.asset != N::kCreatureShowNone) {
            sound = AssetAt(*lists, p.asset, T::AssetKind::Sound);
            if (!sound) return Refuse(Miss::Index, p);
        }
        ran = CP::PlayAudio(audio, sound, p.volume, p.pitch, (p.flags & N::kCreatureShowRestart) != 0);
        break;
    }
    case N::kCreatureShowBurst: {
        if (DistanceSquared(place, ue_wrap::FVector{}) > kNear * kNear) return Refuse(Miss::Far, p);
        void* const particle = ComponentAt(*lists, mirror, p.component);
        if (!particle || !CP::IsParticleComponent(particle)) return Refuse(Miss::Component, p);
        ran = CP::Burst(particle, place, (p.flags & N::kCreatureShowRestart) != 0);
        break;
    }
    case N::kCreatureShowEffectOn: {
        if (DistanceSquared(place, ue_wrap::FVector{}) > kNear * kNear) return Refuse(Miss::Far, p);
        void* const on = ComponentAt(*lists, mirror, p.component);
        if (!on || !CP::IsSceneComponent(on)) return Refuse(Miss::Component, p);
        void* const effect = AssetAt(*lists, p.asset, T::AssetKind::Effect);
        if (!effect) return Refuse(Miss::Index, p);
        const ue_wrap::FRotator turn{p.turn[0], p.turn[1], p.turn[2]};
        const ue_wrap::FVector scale{p.scale[0], p.scale[1], p.scale[2]};
        ran = ue_wrap::emitter::SpawnAttached(on, effect, place, turn, scale) != nullptr;
        break;
    }
    case N::kCreatureShowSoundFlat: {
        void* const sound = AssetAt(*lists, p.asset, T::AssetKind::Sound);
        if (!sound) return Refuse(Miss::Index, p);
        float duration = 0.f;
        bool looping = false;
        CP::ReadSound(sound, duration, looping);
        if (looping) return Refuse(Miss::Looping, p);
        ue_wrap::engine::PlaySound2D(mirror, sound, p.volume, p.pitch, 0.f, true);
        ++g_flatPlayed;
        g_lastFlat = sound;
        ran = true;
        break;
    }
    case N::kCreatureShowParticleStop: {
        void* const particle = ComponentAt(*lists, mirror, p.component);
        if (!particle || !CP::IsParticleComponent(particle)) return Refuse(Miss::Component, p);
        ran = ue_wrap::emitter::Deactivate(particle);
        break;
    }
    default:
        break;
    }
    if (!ran) Refuse(Miss::Failed, p);
}

// A montage that waited `seconds` for its copy goes on from where the host's has come to, along its own sections; false
// when it has ended there. Once aged it is placed by position alone, for a named section moves the montage to that
// section's start and the position is lost; so a named one is aged from that start. A looping one, one held under a
// frame and one whose sections do not read are played as sent. MTA sends the time its running animation has had
// (reference/mtasa-blue/Server/mods/deathmatch/logic/packets/CEntityAddPacket.cpp:954-980) and a client runs it only
// while it is still in progress (reference/mtasa-blue/Client/mods/deathmatch/logic/CClientPed.cpp:5780-5794).
bool Aged(const T::Lists& lists, N::CreatureShowPayload& p, float seconds) {
    if (p.op != N::kCreatureShowMontage || (p.flags & N::kCreatureShowLooping) != 0 || p.tag != lists.tag ||
        seconds < kFrameSeconds)
        return true;
    void* const montage = AssetAt(lists, p.asset, T::AssetKind::Montage);
    const int section = p.section == N::kCreatureShowNone ? -1 : p.section;
    CP::MontageWalk walk{};
    if (!montage || !(p.pitch > 0.f) || !CP::WalkMontage(montage, section, p.position, seconds * p.pitch, walk))
        return true;
    p.position = walk.position;
    p.section = N::kCreatureShowNone;
    return !walk.ended;
}

// A held timeline look is aged by the time it waited, as a held montage is.
void AgeLook(void* mirror, N::CreatureShowPayload& p, uint64_t waitedMs) {
    const coop::npc_mirror_brain::Family* const family = coop::npc_mirror_brain::ParkedFamilyOf(R::ClassOf(mirror));
    if (!family || p.section >= family->lookCount) return;
    const coop::npc_mirror_brain::Look& look = family->looks[p.section];
    if (look.kind != coop::npc_mirror_brain::Look::Kind::Timeline) return;
    p.value = coop::creature_look::AgedPlace(p.value, waitedMs, coop::creature_look::LengthMs(mirror, look));
}

void DropHeld() {
    g_held.clear();
    g_heldLooks.clear();
    coop::mirror_defer::ForgetAllHostWords();
}

void OnWorldChange() noexcept { DropHeld(); }

}  // namespace

bool RunSelftest() {
    using Kind = coop::npc_mirror_brain::Look::Kind;
    namespace L = coop::creature_look;
    int checks = 0, failed = 0;
    const auto holds = [&](const char* what, bool held) {
        ++checks;
        if (held) return;
        ++failed;
        UE_LOGE("creature_show_copy selftest FAIL: %s", what);
    };
    holds("a resting timeline stays at rest however long it waited", L::AgedPlace(-1, 9000, 5000) == -1);
    holds("a running one that did not wait keeps its place", L::AgedPlace(0, 0, 5000) == 0);
    holds("one that waited goes on by that time", L::AgedPlace(1200, 800, 5000) == 2000);
    holds("one a millisecond short of its length still runs", L::AgedPlace(4800, 199, 5000) == 4999);
    holds("one that reached its length is at rest", L::AgedPlace(4800, 200, 5000) == -1);
    holds("an unknown length ends nothing", L::AgedPlace(4800, 900, 0) == 5700);
    holds("two places of a running timeline are the same news", L::Same(Kind::Timeline, 0, 4000));
    holds("a timeline that started or stopped is news",
          !L::Same(Kind::Timeline, -1, 0) && !L::Same(Kind::Timeline, 4000, -1));
    holds("two resting timelines are the same news", L::Same(Kind::Timeline, -1, -1));
    holds("another look is compared by its value", L::Same(Kind::Int, 3, 3) && !L::Same(Kind::Int, 3, 4));
    holds("a fade and an aim are compared by their value",
          L::Same(Kind::Fade, 1, 1) && !L::Same(Kind::Fade, 0, 1) && !L::Same(Kind::Aim, 0, 1));
    holds("a pitch is news from two tenths on", L::Same(Kind::Pitch, 9, 10) && !L::Same(Kind::Pitch, 8, 10));
    holds("an aim spans its numbers",
          L::AimValue(-90.f, 0.f) == 0 && L::AimValue(90.f, -4.f) == coop::npc_mirror_brain::kAimMax);
    float pitch = 0.f, yaw = 0.f;
    L::AimTurn(L::AimValue(-31.f, -171.f), pitch, yaw);  // a turn comes back within two degrees, yaw by its 360
    holds("an aim comes back within two degrees", std::abs(pitch + 31.f) <= 2.f && std::abs(yaw - 189.f) <= 2.f);
    int32_t colour = 0, held = 0;
    float hue = 0.f, shade = 0.f, value = 0.f;
    const bool packed = L::HueValue(213.f, 0.62f, 0.87f, colour);
    L::HueParts(colour, hue, shade, value);
    holds("a colour comes back within its steps", packed && std::abs(hue - 213.f) <= 0.05f &&
                                                      std::abs(shade - 0.62f) <= 0.001f &&
                                                      std::abs(value - 0.87f) <= 0.001f);
    holds("a colour's parts are held in their ranges",
          L::HueValue(400.f, 2.f, -1.f, colour) && L::HueValue(360.f, 1.f, 0.f, held) && colour == held);
    holds("the top of every part is a number below zero", L::HueValue(360.f, 1.f, 1.f, colour) && colour == -1);
    holds("a colour with a part not finite is not read",
          !L::HueValue(std::numeric_limits<float>::quiet_NaN(), 0.f, 0.f, colour) &&
              !L::HueValue(0.f, std::numeric_limits<float>::infinity(), 0.f, colour));
    if (failed == 0) UE_LOGI("creature_show_copy selftest: ALL PASS (%d checks)", checks);
    return failed == 0;
}

void Install(N::Session* session) {
    g_session = session;
    static bool s_listening = false;
    if (!s_listening) s_listening = ue_wrap::world_identity::AddWorldChangeListener(&OnWorldChange);
    coop::family_prop::SetCopyListeners(&OnMirrorBound, &OnMirrorEnded);
}

void OnShow(const N::CreatureShowPayload& p) {
    N::Session* const s = g_session;
    if (!s || !s->connected() || s->role() != N::Role::Client) return;
    if (coop::dev::show_red::DrillOn()) ++g_received[p.eid];
    if (void* const mirror = MirrorActor(p.eid)) return Apply(mirror, p);
    if (IsState(p)) return Hold(p);
    // A one-shot sound that replaced a held one: the held one plays on the host no longer.
    if (p.op == N::kCreatureShowAudioPlay) {
        const auto it = g_held.find(p.eid);
        if (it != g_held.end()) Unhold(it->second, PlaceOf(p));
    }
    Refuse(Miss::NoCopy, p);
}

void OnMirrorBound(uint32_t eid) {
    // The class's lists are built at its copy's bind, not at its first show, in the middle of what it does.
    void* const mirror = MirrorActor(eid);
    void* const cls = mirror ? R::ClassOf(mirror) : nullptr;
    const T::Lists* const lists = cls && coop::npc_mirror_brain::ParkedFamilyOf(cls) ? T::Of(cls) : nullptr;
    if (g_lookObserver && mirror) g_lookObserver(LookPoint::Bind, eid, mirror, nullptr, 0);  // [dev]
    const auto it = g_held.find(eid);
    const auto lit = g_heldLooks.find(eid);
    if (it == g_held.end() && lit == g_heldLooks.end()) return;
    if (!mirror) {
        UE_LOGW("creature_show: CLIENT eid=%u has no live copy at its bind -- its states stay held", eid);
        return;
    }
    size_t played = 0, held = 0;
    // The looks first, in the row's order: no state is played on the creature before its look.
    if (lit != g_heldLooks.end()) {
        const HeldLooks looks = lit->second;
        g_heldLooks.erase(lit);
        const uint64_t now = coop::net::NowMs();
        for (int i = 0; i < N::kCreatureShowLooks; ++i) {
            if (!(looks.has & (1u << i))) continue;
            N::CreatureShowPayload p = looks.at[i];
            if (!coop::dev::show_red::PlaysHeldAsSent()) AgeLook(mirror, p, now - looks.since[i]);  // [dev] red aged
            Apply(mirror, p);
            ++played;
            ++held;
        }
    }
    if (it != g_held.end()) {
        const std::vector<Held> states = std::move(it->second);
        g_held.erase(it);
        const uint64_t now = coop::net::NowMs();
        held += states.size();
        for (const Held& state : states) {
            N::CreatureShowPayload p = state.p;
            if (lists && !coop::dev::show_red::PlaysHeldAsSent() &&  // [dev] red aged
                !Aged(*lists, p, static_cast<float>(now - state.at) / 1000.f))
                continue;
            Apply(mirror, p);
            ++played;
        }
    }
    UE_LOGI("creature_show: CLIENT eid=%u bound -- %zu of %zu held state(s) played", eid, played, held);
}

void OnMirrorEnded(uint32_t eid) {
    if (!g_held.empty()) g_held.erase(eid);
    if (!g_heldLooks.empty()) g_heldLooks.erase(eid);
    coop::mirror_defer::ForgetHostWords(eid);
}

void OnDisconnect() {
    uint32_t missed = 0;
    for (uint32_t& n : g_missed) {
        missed += n;
        n = 0;
    }
    if (missed > 0 || !g_held.empty() || !g_heldLooks.empty())
        UE_LOGI("creature_show: CLIENT session end -- %u show(s) not played (%u state(s) past the hold's bounds), %zu "
                "creature(s) still held, %zu with looks", missed, g_heldDropped, g_held.size(), g_heldLooks.size());
    g_heldDropped = 0;
    g_tagSaid.clear();
    g_received.clear();
    g_refused.clear();
    DropHeld();
}

void SetLookObserver(LookObserver observer) { g_lookObserver = observer; }

uint32_t Missed(uint32_t eid) {
    const auto it = g_refused.find(eid);
    return it == g_refused.end() ? 0 : it->second;
}

bool Holds(uint32_t eid) { return g_held.count(eid) || g_heldLooks.count(eid); }

bool InApply() { return g_inApply; }

uint32_t FlatPlayed(void*& lastSound) {
    lastSound = g_lastFlat;
    return g_flatPlayed;
}

uint32_t Received(uint32_t eid) {
    const auto it = g_received.find(eid);
    return it == g_received.end() ? 0 : it->second;
}

}  // namespace coop::creature_show_copy
