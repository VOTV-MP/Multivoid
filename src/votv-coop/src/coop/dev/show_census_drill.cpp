// coop/dev/show_census_drill.cpp -- the drive of coop/dev/show_census.h, row show_census=drill, two games. The host
// raises a zombie, a fossilhound, a Geom Octa and a green wisp beside the guest, one after another, and leaves each a
// measuring window to act (its end is no verdict); at the end of theirs the guest strikes the zombie and the hound with
// an axe, as creature_hit_drill does. Then the host walks to the base and stands there with rain, lights and radios on.
// A census has no FAIL: the host says `rig: VERDICT showcensus PASS|INVALID`. The bounds only end a wait whose event
// never came.

#include "coop/dev/show_census.h"

#include "drill_creature_stage.h"  // the stage of the creature drills (src-local)
#include "drill_turns.h"           // the two-peer turns (src-local)

#include "harness/autotest.h"  // IsClientRole

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/creatures/creature_show_table.h"
#include "coop/dev/director/director.h"
#include "coop/dev/frame_gaps.h"
#include "coop/player/players_registry.h"
#include "coop/player/shelter_spot.h"
#include "coop/session/rig_verdict.h"
#include "coop/world/weather_rain.h"

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/component_calls.h"
#include "ue_wrap/core/kismet_timer.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/devices/lightswitch.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/world/media_device.h"

#include <algorithm>
#include <cwchar>
#include <string>
#include <vector>

namespace coop::dev::show_census {
namespace {

namespace TU = coop::dev::drill_turns;
namespace ST = coop::dev::drill_stage;
namespace PS = harness::autotest::peer_signal;
namespace PL = coop::players;
namespace E  = ue_wrap::engine;
namespace R  = ue_wrap::reflection;
namespace CC = ue_wrap::component_calls;
namespace T  = coop::creature_show_table;
using ue_wrap::FVector;

constexpr char kTag[] = "showcensus";
constexpr int kWindowSec = 60;
constexpr int kDisarmedSec = 30;

struct Creature {
    const char* step;
    const wchar_t* cls;
    const wchar_t* path;
    float distance;
    bool struck;   // the guest hits it once, at the end of its window: an axe's blow can kill it
    bool guarded;  // both players are held invincible: a minute of its attacks would end the run
    bool putOnGuest;  // set onto the guest's puppet at half the window, as wisp_drill touches
    bool mayBeSilent; // no show in its window is an answer, not a failed measurement
};
const Creature kCreatures[] = {
    {"zombie", L"npc_zombie_C", L"/Game/objects/npc/npc_zombie.npc_zombie_C", ST::kMeleeCm, true, true, false, false},
    {"hound", L"fossilhound_C", L"/Game/objects/fossilhound.fossilhound_C", ST::kMeleeCm, true, true, false, false},
    {"octa", L"geomOcta_C", L"/Game/objects/misc/geomOcta.geomOcta_C", ST::kRangedCm, false, true, false, false},
    {"wisp", L"wisp_g_C", L"/Game/objects/wisp_g.wisp_g_C", ST::kRangedCm, false, false, true, true},
};

struct Raised {
    ue_wrap::CachedObjRef ref;
    void* actor = nullptr;  // for the census's count, which outlives the body
};

bool g_audioProbed = false, g_particleProbed = false;

// ---- the guest ----

std::string Run(int, const std::string& command) {
    const std::string answer = ST::GuestCommand(command);
    return answer.empty() ? "INVALID unknown command " + command : answer;
}

// ---- the host ----

// Stands the creature `distance` cm ahead of the guest's puppet, with its element.
bool Raise(const Creature& c, Raised& out) {
    void* actor = nullptr;
    bool element = false;
    TU::OnGT([&] {
        FVector want{};
        if (!ST::PlaceAhead(ST::Puppet(), c.distance, want)) return;
        element = ST::StandAt(c.cls, c.path, want, actor);
        if (!actor) return;
        out.ref.Set(actor);
        out.actor = actor;
    });
    if (actor && element) return true;
    TU::Invalid("the %s did not stand (%s)", c.step, actor ? "no element" : "not spawned");
    return false;
}

// ---- the component states ----

void* ComponentOf(void* actor, const wchar_t* baseName) {
    void* base = R::FindClass(baseName);
    const T::Lists* const lists = actor ? T::Of(R::ClassOf(actor)) : nullptr;
    if (!base || !lists) return nullptr;
    for (const T::Component& c : lists->components) {
        void* const component = *reinterpret_cast<void**>(static_cast<uint8_t*>(actor) + c.offset);
        if (component && R::IsDescendantOfAny(R::ClassOf(component), &base, 1)) return component;
    }
    return nullptr;
}

void SayState(const char* when, const ue_wrap::CachedObjRef& component, bool audio) {
    TU::OnGT([&] {
        void* const c = component.Get();
        if (!c) {
            UE_LOGI("show_census: PROBE %hs gone", when);
            return;
        }
        SetProbing(true);
        bool active = false;
        const bool activeRead = CC::IsActive(c, active);
        int playing = -1;
        if (audio) {
            if (void* const fn = R::FindDispatchFunctionCached(R::ClassOf(c), L"IsPlaying")) {
                ue_wrap::ParamFrame frame(fn);
                if (frame.valid() && ue_wrap::Call(c, frame)) playing = frame.Get<bool>(L"ReturnValue") ? 1 : 0;
            }
        }
        SetProbing(false);
        UE_LOGI("show_census: PROBE %hs component=%ls isPlaying=%d bIsActive=%d", when, R::ToString(R::NameOf(c)).c_str(),
                playing, activeRead ? (active ? 1 : 0) : -1);
    });
}

void CallVerb(const ue_wrap::CachedObjRef& component, const wchar_t* verb) {
    TU::OnGT([&] {
        void* const c = component.Get();
        if (!c) return;
        SetProbing(true);
        const bool ran = std::wstring(verb) == L"Activate" ? CC::Activate(c, true) : CC::CallParamlessNamed(c, verb);
        SetProbing(false);
        UE_LOGI("show_census: PROBE called %ls ran=%d", verb, ran ? 1 : 0);
    });
}

void SaySound(const ue_wrap::CachedObjRef& component) {
    TU::OnGT([&] {
        void* const c = component.Get();
        if (!c) return;
        const int32_t at = R::FindPropertyOffset(R::ClassOf(c), L"Sound");
        void* const sound = at >= 0 ? *reinterpret_cast<void**>(static_cast<uint8_t*>(c) + at) : nullptr;
        float duration = -1.f;
        int looping = -1;
        if (sound) {
            const int32_t off = R::FindPropertyOffset(R::ClassOf(sound), L"Duration");
            if (off >= 0) duration = *reinterpret_cast<float*>(static_cast<uint8_t*>(sound) + off);
            int32_t byte = -1;
            uint8_t mask = 0;
            if (R::FindBoolProperty(R::ClassOf(sound), L"bLooping", byte, mask) && byte >= 0)
                looping = (static_cast<uint8_t*>(sound)[byte] & mask) ? 1 : 0;
        }
        UE_LOGI("show_census: PROBE audio sound=%ls duration=%.2f bLooping=%d",
                sound ? R::ToString(R::NameOf(sound)).c_str() : L"-", duration, looping);
    });
}

// The first audio and the first particle component a raised creature holds, each once over the run: what they read
// while playing, after Stop and after Deactivate, at once and some frames later.
void Probe(const Raised& raised) {
    ue_wrap::CachedObjRef audio, particle;
    TU::OnGT([&] {
        void* const actor = raised.ref.Get();
        if (!actor) return;
        if (!g_audioProbed)
            if (void* const c = ComponentOf(actor, L"AudioComponent")) audio.Set(c);
        if (!g_particleProbed)
            if (void* const c = ComponentOf(actor, L"ParticleSystemComponent")) particle.Set(c);
    });
    if (audio.Raw()) {
        g_audioProbed = true;
        SaySound(audio);
        SayState("audio before", audio, true);
        CallVerb(audio, L"Activate");
        ST::Frames(5);
        SayState("audio playing", audio, true);
        CallVerb(audio, L"Stop");
        SayState("audio after-Stop at once", audio, true);
        ST::Frames(30);
        SayState("audio after-Stop 30 frames", audio, true);
        CallVerb(audio, L"Activate");
        ST::Frames(5);
        CallVerb(audio, L"Deactivate");
        SayState("audio after-Deactivate at once", audio, true);
        ST::Frames(30);
        SayState("audio after-Deactivate 30 frames", audio, true);
    }
    if (particle.Raw()) {  // a particle component has no Stop: Deactivate alone
        g_particleProbed = true;
        SayState("particle before", particle, false);
        CallVerb(particle, L"Activate");
        ST::Frames(5);
        SayState("particle active", particle, false);
        CallVerb(particle, L"Deactivate");
        SayState("particle after-Deactivate at once", particle, false);
        ST::Frames(30);
        SayState("particle after-Deactivate 30 frames", particle, false);
    }
}

// ---- the creature windows ----

// The creature's measuring window: nothing is judged at its end but that it showed something.
void Window(const Creature& c, const Raised& raised) {
    bool gone = false, put = false;
    for (int i = 0; i < kWindowSec * 10; ++i) {
        if (i % 10 == 0)
            TU::OnGT([&] {
                void* const actor = raised.ref.Get();
                if (!actor) {
                    if (!gone) UE_LOGI("show_census: the %hs is gone at %d s of its window", c.step, i / 10);
                    gone = true;
                    return;
                }
                if (std::wcscmp(c.cls, L"npc_zombie_C") == 0) ue_wrap::kismet_timer::Clear(actor, ST::kStuckTimer);
                FVector at{};
                void* const puppet = ST::Puppet();
                if (c.putOnGuest && !put && i / 10 >= kWindowSec / 2 && puppet && E::TryGetActorLocation(puppet, at))
                    put = E::SetActorLocation(actor, at);
            });
        ::Sleep(100);
    }
}

bool Creatures() {
    for (const Creature& c : kCreatures) {
        TU::StepIs(c.step);
        if (c.guarded) {
            bool held = false;
            TU::OnGT([&] { held = ST::GuardSelf(true); });
            if (!held) {
                TU::Invalid("startInvinc would not hold on the host");
                return false;
            }
            if (!TU::Asked("guard", 60)) return false;
        }
        Raised raised;
        if (!Raise(c, raised)) return false;
        UE_LOGI("show_census: the %hs stands", c.step);
        Window(c, raised);
        bool stands = false;
        TU::OnGT([&] { stands = raised.ref.Get() != nullptr; });
        if (c.struck && !stands) UE_LOGI("show_census: the %hs left before the guest's blow", c.step);
        if (c.struck && stands) {
            if (!ST::Strike(c.cls, c.step)) return false;
            ST::Frames(120);  // what the blow and a death show
        }
        uint32_t shows = 0;
        TU::OnGT([&] { shows = ShowsOf(raised.actor); });
        UE_LOGI("show_census: the %hs made %u shows", c.step, shows);
        if (shows == 0 && !c.mayBeSilent) {
            TU::Invalid("the %s made no show in its window", c.step);
            return false;
        }
        Probe(raised);
        TU::OnGT([&] {
            if (void* const actor = raised.ref.Get()) E::DestroyActor(actor);
        });
        if (c.guarded) {
            TU::OnGT([&] { ST::GuardSelf(false); });
            if (!TU::Asked("unguard", 60)) return false;
        }
        TU::StepPassed();
    }
    return true;
}

// ---- the base ----

void WalkToBase() {
    std::shared_ptr<coop::director::BackgroundWalk> walk;
    TU::OnGT([&] {
        void* const me = PL::Registry::Get().Local();
        if (!me) return;
        const coop::shelter_spot::Target t = coop::shelter_spot::Choose(me);
        walk = coop::director::StartBackgroundWalk({t.x, t.y, t.z}, 200.f, 240);
    });
    const bool reached = walk && TU::Poll("the host to walk to the base", 300, [&] { return walk->state.load() != 0; }) &&
                         walk->state.load() == 1;
    if (!reached) UE_LOGW("show_census: LEFT OUT -- the host did not reach the base; the phase runs where it stands");
}

// Rain, every light group on and every radio playing; each is said, with what could not be switched on.
void SwitchOn() {
    TU::OnGT([] {
        const bool rain = coop::weather_rain::DebugForceRain(true, 0.6f);
        int lights = 0, radios = 0, radiosFailed = 0;
        struct Found {
            std::vector<void*> objects;
        } roots, sets;
        const auto collect = [](void* ctx, void* obj, int32_t /*index*/) {
            static_cast<Found*>(ctx)->objects.push_back(obj);
        };
        if (void* const cls = ue_wrap::object_index::ClassByName(L"trigger_lightRoot_C"))
            ue_wrap::object_index::ForEachInstance(cls, collect, &roots);
        for (void* root : roots.objects)
            if (ue_wrap::lightswitch::EnsureResolved() && ue_wrap::lightswitch::ApplyGroupState(root, true)) ++lights;
        if (void* const cls = ue_wrap::object_index::ClassByName(L"prop_radio_internet_C"))
            ue_wrap::object_index::ForEachInstance(cls, collect, &sets);
        for (void* radio : sets.objects) {
            namespace M = ue_wrap::media_device;
            M::State state;
            if (M::KindOf(radio) == M::Kind::None || !M::Read(radio, state)) continue;
            if (state.track == 0) state.track = M::CatalogTrack(radio, 0);
            state.playing = true;
            if (M::ApplyState(radio, state) == M::Apply::NoSuchTrack) ++radiosFailed;
            else ++radios;
        }
        UE_LOGI("show_census: BASE rain=%d lightGroups=%d/%zu radios=%d/%zu radiosWithoutTrack=%d", rain ? 1 : 0,
                lights, roots.objects.size(), radios, sets.objects.size(), radiosFailed);
        if (!rain) UE_LOGW("show_census: LEFT OUT -- the rain could not be forced");
    });
}

void SayFrames(const char* what, uint64_t from, uint64_t to) {
    std::vector<float> gaps;
    if (!coop::dev::frame_gaps::Read(from, to, gaps) || gaps.empty()) {
        UE_LOGW("show_census: FRAMES %hs not read (%llu frames)", what, static_cast<unsigned long long>(to - from));
        return;
    }
    double sum = 0.0;
    for (const float g : gaps) sum += g;
    std::sort(gaps.begin(), gaps.end());
    UE_LOGI("show_census: FRAMES %hs n=%zu meanMs=%.3f medianMs=%.3f p99Ms=%.3f", what, gaps.size(), sum / gaps.size(),
            gaps[gaps.size() / 2], gaps[gaps.size() * 99 / 100]);
}

void Base() {
    TU::StepIs("base");
    WalkToBase();
    SwitchOn();
    const uint64_t armedFrom = coop::dev::frame_gaps::Serial();
    ::Sleep(kWindowSec * 1000);  // a measuring window, not a wait for an event
    const uint64_t armedTo = coop::dev::frame_gaps::Serial();
    TU::OnGT([] { SetHooksArmed(false); });
    ST::Frames(30);
    const uint64_t bareFrom = coop::dev::frame_gaps::Serial();
    ::Sleep(kDisarmedSec * 1000);
    const uint64_t bareTo = coop::dev::frame_gaps::Serial();
    TU::OnGT([] {
        SetHooksArmed(true);
        coop::weather_rain::DebugForceRain(false, 0.f);
    });
    SayFrames("base hooks-armed", armedFrom, armedTo);
    SayFrames("base hooks-disarmed", bareFrom, bareTo);
    TU::StepPassed();
}

void RunHost() {
    if (!PS::Begin(TU::Tag()) || !ST::HostUp() || !ST::GuestAlive() || !ST::Night()) return;
    if (!Creatures()) {
        TU::OnGT([] { PrintClosing("the drill ended early"); });
        return;
    }
    Base();
    Totals totals{};
    TU::OnGT([&] {
        PrintClosing("drill end");
        totals = Read();
    });
    coop::rig_verdict::Say(kTag, coop::rig_verdict::Outcome::Pass, "%u shows of %u creatures, %u outside a scope",
                           totals.shows, totals.creatures, totals.outside);
}

}  // namespace

DWORD WINAPI Thread(LPVOID) {
    if (coop::config::ResolveEnum(::coop::config_registry::rows::show_census) != "drill") return 0;
    TU::Open(kTag, kTag);
    coop::dev::frame_gaps::Start();
    if (harness::autotest::IsClientRole())
        TU::RunGuest(&ST::GuestReady, "rejoin", [] {}, &Run);
    else
        RunHost();
    return 0;
}

}  // namespace coop::dev::show_census
