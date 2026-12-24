// coop/dev/show_drill_host.cpp -- the host's steps of the creature shows' drill, the one host with no guest, and the
// thread of both roles. The host raises a creature, waits for what the step expects it to send, destroys it and has the
// guest judge the counts. Then a hound and a zombie holding states wait through a rejoin, and a hound is raised for a
// guest that holds its class. Every wait ends on an event; a bound says INVALID. No player is moved.

#include "coop/dev/show_drill.h"

#include "drill_creature_stage.h"  // the stage of the creature drills (src-local)
#include "drill_turns.h"           // the two-peer turns (src-local)
#include "show_drill_internal.h"

#include "harness/autotest.h"  // IsClientRole
#include "harness/session_runtime.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/creatures/creature_show_table.h"
#include "coop/creatures/npc_mirror_brain.h"  // HostRunBit
#include "coop/dev/frame_gaps.h"
#include "coop/dev/presented_frame.h"
#include "coop/element/registry.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"

#include "ue_wrap/actors/item_spawn.h"
#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/gc_pin.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/kismet_timer.h"
#include "ue_wrap/core/object_path.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/creature_presenter.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_component.h"
#include "ue_wrap/engine/engine_nav.h"
#include "ue_wrap/engine/engine_pawn.h"
#include "ue_wrap/engine/engine_physics.h"

#include <cmath>
#include <cwctype>
#include <string>

namespace coop::dev::show_drill {
namespace {

namespace TU = coop::dev::drill_turns;
namespace ST = coop::dev::drill_stage;
namespace PS = harness::autotest::peer_signal;
namespace PL = coop::players;
namespace T  = coop::creature_show_table;
namespace E  = ue_wrap::engine;
namespace R  = ue_wrap::reflection;
namespace CP = ue_wrap::creature_presenter;
using ue_wrap::FVector;

constexpr float kFarCm = 4000.f;       // the idle bodies' and the prop's Octa's distance from both players
constexpr float kOutOfSphereCm = 1600.f;  // past the Octa's own sphere of 1000 cm
constexpr float kNearOctaCm = 900.f;   // inside that sphere, when the far Octa gets no hum
constexpr float kThrowCmPerSec = 1500.f;
constexpr wchar_t kWaveMember[] = L"scr";  // the hound's scream component

struct Body {
    ue_wrap::CachedObjRef ref;
    uint32_t eid = 0;
    void* cls = nullptr;
    Cls kind = kZombie;
};

ue_wrap::GcPin g_wave;  // the sound set to loop, pinned while it is
bool g_waveWas = false;

// ---- places ----

// A place `cm` from the guest, `turn` degrees off the direction that leads away from the host. Game thread.
bool Away(float cm, float turn, FVector& out) {
    void* const me = PL::Registry::Get().Local();
    void* const puppet = ST::Puppet();
    FVector host{}, guest{};
    if (!me || !puppet || !E::TryGetActorLocation(me, host) || !E::TryGetActorLocation(puppet, guest)) return false;
    float x = guest.X - host.X, y = guest.Y - host.Y;
    if (std::hypot(x, y) < 100.f) x = 1.f, y = 0.f;
    const float yaw = std::atan2(y, x) + turn * 0.0174533f;
    out = {guest.X + cm * std::cos(yaw), guest.Y + cm * std::sin(yaw), guest.Z};
    FVector ground{};
    if (E::ProjectToNav(me, out, {500.f, 500.f, 3000.f}, &ground)) out = {ground.X, ground.Y, ground.Z + 100.f};
    return std::hypot(out.X - host.X, out.Y - host.Y) >= cm - 100.f &&
           std::hypot(out.X - guest.X, out.Y - guest.Y) >= cm - 100.f;
}

// A place kFarCm from both players, a different side for each `which`; a verdict when none is found.
bool FarSpot(int which, FVector& out) {
    bool found = false;
    TU::OnGT([&] {
        constexpr float kTurns[] = {0.f, 180.f, 60.f, -60.f, 120.f, -120.f, 30.f, -30.f, 90.f, -90.f};
        constexpr int kCount = static_cast<int>(sizeof(kTurns) / sizeof(kTurns[0]));
        for (int i = 0; i < kCount && !found; ++i) found = Away(kFarCm, kTurns[(which + i) % kCount], out);
    });
    if (!found) TU::Invalid("no place %.0f cm from both players was found", kFarCm);
    return found;
}

bool Ahead(float cm, FVector& out) {
    bool found = false;
    TU::OnGT([&] { found = ST::PlaceAhead(ST::Puppet(), cm, out); });
    if (!found) TU::Invalid("the guest's puppet could not be read");
    return found;
}

// ---- bodies ----

bool Raise(Cls kind, const FVector& want, Body& out, void (*spawned)(void*) = nullptr) {
    void* actor = nullptr;
    bool element = false;
    TU::OnGT([&] {
        element = ST::StandAt(kClass[kind].cls, kClass[kind].path, want, actor, spawned);
        if (!element) return;
        out.ref.Set(actor);
        out.eid = static_cast<uint32_t>(coop::element::Registry::Get().EidForActor(actor));
        out.cls = R::ClassOf(actor);
        out.kind = kind;
    });
    if (element) {
        UE_LOGI("show: a %ls stands, eid=%u", kClass[kind].cls, out.eid);
        return true;
    }
    TU::Invalid("no %ls stood (%s)", kClass[kind].cls, actor ? "no element" : "not spawned");
    return false;
}

bool Seen(const Body& b) { return TU::Asked("seen " + std::to_string(b.eid), 90); }

void Destroy(const Body& b) {
    TU::OnGT([&] {
        if (void* const actor = b.ref.Get()) E::DestroyActor(actor);
    });
}

void Say(const Body& b) {
    std::string said;
    SentStat stat;
    TU::OnGT([&] {
        said = SaySent(b.eid, b.cls);
        stat = StatOf(b.eid);
    });
    UE_LOGI("show: eid=%u %ls sent %hs, in %u messages", b.eid, kClass[b.kind].cls, said.c_str(), stat.messages);
}

// The creature destroyed, what was sent for it said, and the guest asked to judge its counts.
bool Judged(const Body& b) {
    Destroy(b);
    ST::Frames(60);
    Say(b);
    std::string list;
    TU::OnGT([&] { list = SentList(b.eid, b.kind == kOcta); });
    return TU::Asked("judge " + std::to_string(b.eid) + " " + Narrow(kClass[b.kind].cls) + " " + list, 90);
}

// Waits until the creature has sent what `want` names, its stuck timer held off.
bool Sends(const Body& b, Want want, const char* what, int seconds) {
    return TU::Poll(what, seconds, [&] {
        void* const actor = b.ref.Get();
        if (!actor) return false;
        if (b.kind == kZombie || b.kind == kBucket) ue_wrap::kismet_timer::Clear(actor, ST::kStuckTimer);
        return CountSent(b.eid, actor, want) > 0;
    });
}

// ---- a: the zombie ----

bool StepZombie() {
    TU::StepIs("a");
    Body z;
    FVector want{};
    if (!Ahead(ST::kMeleeCm, want) || !Raise(kZombie, want, z) || !Seen(z)) return false;
    const bool acted = TU::Poll("the zombie's attack, hit sound and voice", 90, [&] {
        void* const actor = z.ref.Get();
        if (!actor) return false;
        ue_wrap::kismet_timer::Clear(actor, ST::kStuckTimer);
        return CountSent(z.eid, actor, Want::Attack) && CountSent(z.eid, actor, Want::Impact) &&
               CountSent(z.eid, actor, Want::Voice);
    });
    if (!acted) {
        Say(z);
        TU::Invalid("the zombie sent no attack montage, hit sound and voice in 90 s");
        return false;
    }
    if (!ST::Strike(kClass[kZombie].cls, "zombie")) return false;
    ST::Frames(120);  // what the blow shows
    if (!Judged(z)) return false;
    TU::StepPassed();
    return true;
}

// ---- h: the zombie's helmet ----

// The guest strikes until the host's creature has no armour left; false with a verdict said.
bool StrikeOffHelmet(const Body& z) {
    constexpr int kBlows = 10;
    for (int blow = 0; blow <= kBlows; ++blow) {
        float armour = 0.f;
        bool read = false;
        TU::OnGT([&] {
            void* const actor = z.ref.Get();
            if (actor) ue_wrap::kismet_timer::Clear(actor, ST::kStuckTimer);
            read = ReadArmour(actor, armour);
        });
        if (!read || (blow == 0 && armour <= 0.f)) {
            TU::Invalid("no armour could be read on the host's helmeted zombie");
            return false;
        }
        if (armour <= 0.f) {
            UE_LOGI("show: the helmet is off after %d blow(s)", blow);
            return true;
        }
        if (blow < kBlows && !ST::Strike(kClass[kBucket].cls, "helmeted zombie")) return false;
    }
    TU::Invalid("%d blows left the helmet on", kBlows);
    return false;
}

bool StepHelmet() {
    TU::StepIs("h");
    Body z;
    FVector want{};
    if (!Ahead(ST::kMeleeCm, want) || !Raise(kBucket, want, z) || !Seen(z) || !StrikeOffHelmet(z)) return false;
    if (!TU::Poll("the helmet's armour to be sent", 30, [&] { return StatOf(z.eid).lastLook == 0; })) {
        TU::Invalid("no armour of 0 was sent for the zombie");
        return false;
    }
    uint32_t broke = 0, sent = 0;
    TU::OnGT([&] {
        if (void* const actor = z.ref.Get()) broke = CountSent(z.eid, actor, Want::HelmetBreak);
        sent = StatOf(z.eid).messages;
    });
    if (!broke) {
        Say(z);
        TU::Fail("the host sent no sound of the helmet breaking");
        return false;
    }
    ST::Frames(120);  // what the blows show
    if (!TU::Asked("helmet " + std::to_string(z.eid) + " " + std::to_string(sent), 90) || !Judged(z)) return false;
    TU::StepPassed();
    return true;
}

// ---- b: the hound ----

// The host hides or shows the hound; the guest reads its mirror once every message sent for it has come.
bool Hidden(const Body& h, bool hidden) {
    TU::OnGT([&] {
        if (void* const actor = h.ref.Get()) E::SetActorHiddenInGame(actor, hidden);
    });
    const int value = hidden ? 1 : 0;
    if (!TU::Poll("the hound's look to be sent", 30, [&] { return StatOf(h.eid).lastLook == value; })) {
        TU::Invalid("no look %d was sent for the hound", value);
        return false;
    }
    uint32_t sent = 0;
    TU::OnGT([&] { sent = StatOf(h.eid).messages; });
    return TU::Asked("hidden " + std::to_string(h.eid) + " " + std::to_string(value) + " " + std::to_string(sent), 90);
}

bool StepHound() {
    TU::StepIs("b");
    Body h;
    FVector want{};
    // Farther than the zombie: the hound walks to its bite, and every fourth step is its voice.
    if (!Ahead(ST::kRangedCm, want) || !Raise(kHound, want, h) || !Seen(h)) return false;
    if (!Sends(h, Want::AnyMontage, "the hound's bite", 90)) {
        Say(h);
        TU::Invalid("the hound sent no bite montage in 90 s");
        return false;
    }
    if (!Hidden(h, true) || !Hidden(h, false) || !Judged(h)) return false;
    TU::StepPassed();
    return true;
}

// ---- c: the Octa's angry hum ----

bool Move(const Body& b, float cm) {
    bool moved = false;
    TU::OnGT([&] {
        void* const actor = b.ref.Get();
        FVector at{};
        moved = actor && Away(cm, 0.f, at) && E::SetActorLocation(actor, at);
    });
    if (!moved) TU::Invalid("the Octa could not be moved to %.0f cm of the guest", cm);
    return moved;
}

float SphereRadiusOf(void* sphere) {
    void* const fn = sphere ? R::FindDispatchFunctionCached(R::ClassOf(sphere), L"GetScaledSphereRadius") : nullptr;
    ue_wrap::ParamFrame frame(fn);
    return fn && frame.valid() && ue_wrap::Call(sphere, frame) ? frame.Get<float>(L"ReturnValue") : 0.f;
}

void NameBrick(void* ctx, void* actor) { ue_wrap::prop::WritePropName(actor, *static_cast<R::FName*>(ctx)); }

// A simulating brick, level and without gravity, sent from outside the Octa's prop sphere at its middle.
bool Throw(const Body& octa, ue_wrap::CachedObjRef& prop) {
    bool thrown = false;
    TU::OnGT([&] {
        void* const actor = octa.ref.Get();
        FVector at{};
        if (!actor || !E::TryGetActorLocation(actor, at)) return;
        const float radius = SphereRadiusOf(ComponentNamed(actor, L"propAggroSphere"));
        if (radius <= 0.f) return;
        R::FName brick = ue_wrap::fname_utils::StringToFName(L"brick");
        void* const p = ue_wrap::item_spawn::Spawn(L"prop_C", {at.X + radius + 300.f, at.Y, at.Z}, &NameBrick, &brick);
        void* const mesh = p ? ue_wrap::prop::GetStaticMesh(p) : nullptr;
        if (!mesh) return;
        prop.Set(p);
        thrown = E::SetComponentSimulatePhysics(mesh, true) && E::SetComponentEnableGravity(mesh, false) &&
                 E::SetComponentLinearVelocity(mesh, -kThrowCmPerSec, 0.f, 0.f);
        UE_LOGI("show: a brick thrown from %.0f cm, the prop sphere %.0f cm, sent=%d", radius + 300.f, radius,
                thrown ? 1 : 0);
    });
    if (!thrown) TU::Invalid("no brick could be thrown at the Octa");
    return thrown;
}

void Remove(const ue_wrap::CachedObjRef& prop) {
    TU::OnGT([&] {
        if (void* const p = prop.Get()) E::DestroyActor(p);
    });
}

bool StepOcta() {
    TU::StepIs("c");
    // Raised past its own sphere and moved in, so that its hum is not made inside its birth.
    Body seeing;
    FVector want{};
    bool placed = false;
    TU::OnGT([&] { placed = Away(kOutOfSphereCm, 0.f, want); });
    if (!placed) TU::Invalid("no place %.0f cm from the guest was found", kOutOfSphereCm);
    if (!placed || !Raise(kOcta, want, seeing) || !Seen(seeing) || !Move(seeing, ST::kRangedCm)) return false;
    if (!Sends(seeing, Want::AngryHum, "the Octa's angry hum", 60)) {
        Say(seeing);
        TU::Invalid("the Octa at 600 cm sent no angry hum");
        return false;
    }
    if (!Judged(seeing)) return false;

    Body struck;
    ue_wrap::CachedObjRef brick;
    if (!FarSpot(0, want) || !Raise(kOcta, want, struck) || !Seen(struck) || !Throw(struck, brick)) return false;
    if (!Sends(struck, Want::AngryHum, "the hum of the Octa the brick is thrown at", 15)) {
        UE_LOGI("show: no hum from the far Octa -- it is brought to %.0f cm of the guest", kNearOctaCm);
        Remove(brick);
        if (!Move(struck, kNearOctaCm) || !Throw(struck, brick)) return false;
        if (!Sends(struck, Want::AngryHum, "the hum of the near Octa", 30)) {
            Say(struck);
            TU::Invalid("the Octa a brick was thrown at sent no angry hum");
            return false;
        }
    }
    ST::Frames(300);  // a second hum would have come
    Remove(brick);
    if (!Judged(struck)) return false;
    TU::StepPassed();
    return true;
}

// ---- d: the act inside a birth ----

bool StepBirth() {
    TU::StepIs("d");
    FVector want{};
    bool placed = false;
    TU::OnGT([&] {
        void* const me = PL::Registry::Get().Local();
        placed = me && E::TryGetActorLocation(me, want);
    });
    if (!placed) TU::Invalid("the host's player could not be read");
    Body o;
    if (!placed || !Raise(kOcta, want, o)) return false;
    uint32_t kept = 0;
    TU::OnGT([&] {
        if (void* const actor = o.ref.Get()) kept = CountKept(o.eid, actor, Want::AngryHum);
    });
    if (!kept) {
        Say(o);
        TU::Invalid("the host kept no angry hum of the Octa's birth");
        return false;
    }
    UE_LOGI("show: eid=%u its angry hum was an act kept for its birth, sent behind its spawn (%u)", o.eid, kept);
    if (!Seen(o) || !Judged(o)) return false;
    TU::StepPassed();
    return true;
}

// ---- e: a joiner's states ----

// The hound's scream set to loop and started, hidden; the zombie's attack montage, very slow; both outside any run.
bool GiveStates(const Body& hound, const Body& zombie, std::string& wavePath) {
    bool given = false;
    TU::OnGT([&] {
        void* const h = hound.ref.Get();
        void* const z = zombie.ref.Get();
        void* const scream = ComponentNamed(h, kWaveMember);
        void* const sound = scream ? CP::AudioSound(scream) : nullptr;
        void* const mesh = ComponentNamed(z, L"Mesh");
        const T::Lists* const lists = z ? T::Of(R::ClassOf(z)) : nullptr;
        void* montage = nullptr;
        for (size_t i = 0; lists && i < lists->assets.size() && !montage; ++i) {
            std::wstring path = lists->assets[i].path;
            for (wchar_t& c : path) c = static_cast<wchar_t>(std::towlower(c));
            if (lists->assets[i].kind == T::AssetKind::Montage && path.find(L"attack") != std::wstring::npos)
                montage = lists->assets[i].object;
        }
        if (!sound || !mesh || !montage || !SetLooping(sound, true, &g_waveWas)) return;
        if (!g_wave.Pin(sound)) return;
        wavePath = Narrow(ue_wrap::object_path::Of(sound));
        given = E::PlayAudioComponent(scream) &&
                CP::PlayMontage(mesh, montage, 0.02f, 0.f, CP::MontageSectionName(montage, 0)) &&
                E::SetActorHiddenInGame(h, true);
    });
    if (!given) TU::Invalid("the hound's loop or the zombie's montage could not be started");
    return given;
}

void RestoreWave() {
    TU::OnGT([] {
        if (!g_wave.Held()) return;
        SetLooping(g_wave.Raw(), g_waveWas, nullptr);
        g_wave.Release();
    });
}

bool Rejoined() {
    if (!TU::Asked("rejoin", 60)) return false;
    if (!TU::Poll("the guest to leave", 300, [] { return !harness::session_runtime::Session().IsSlotWorldReady(1); })) {
        TU::Invalid("the guest never left (the rig's --rejoin)");
        return false;
    }
    if (!ST::GuestAlive()) return false;
    return TU::Asked("guard", 900);  // answered by the new life once its join is done
}

bool StepRejoin() {
    TU::StepIs("e");
    Body hound, zombie;
    FVector houndAt{}, zombieAt{};
    if (!FarSpot(1, houndAt) || !Raise(kHound, houndAt, hound)) return false;
    if (!FarSpot(2, zombieAt) || !Raise(kZombie, zombieAt, zombie) || !Seen(hound) || !Seen(zombie)) return false;
    std::string wavePath;
    if (!GiveStates(hound, zombie, wavePath)) return false;
    if (!TU::Poll("the hidden hound's look to be sent", 30, [&] { return StatOf(hound.eid).lastLook == 1; })) {
        TU::Invalid("no hidden look was sent for the hound");
        return false;
    }
    PS::Mark(kWaveMark, wavePath);
    if (!Rejoined()) return false;

    bool playing = false, montage = false, hidden = false;
    int section = -1;
    float position = 0.f;
    SentStat h, z;
    TU::OnGT([&] {
        void* const actor = hound.ref.Get();
        void* const scream = ComponentNamed(actor, kWaveMember);
        playing = scream && E::IsAudioComponentPlaying(scream);
        montage = ReadMontage(ComponentNamed(zombie.ref.Get(), L"Mesh"), section, position);
        if (!ReadHidden(actor, hidden)) hidden = false;
        h = StatOf(hound.eid);
        z = StatOf(zombie.eid);
    });
    if (!playing || !montage || !hidden) {
        TU::Invalid("on the host itself: the loop plays %d, the montage plays %d, the hound is hidden %d",
                    playing ? 1 : 0, montage ? 1 : 0, hidden ? 1 : 0);
        return false;
    }
    if (h.outside || z.outside) {
        TU::Invalid("an idle body acted: %u sends of the hound's, %u of the zombie's", h.outside, z.outside);
        return false;
    }
    UE_LOGI("show: on the host the loop plays, the montage stands at section %d %.2f s, the hound is hidden", section,
            position);
    const std::string check = "check " + std::to_string(hound.eid) + " " + std::to_string(zombie.eid) + " " +
                              std::to_string(h.toJoiner) + " " + std::to_string(z.toJoiner) + " " +
                              std::to_string(section) + " " + std::to_string(position);
    if (!TU::Asked(check, 180)) return false;
    Destroy(hound);
    Destroy(zombie);
    TU::StepPassed();
    return true;
}

// ---- f: a state for a copy that is not there yet ----

void StartLoop(void* actor) {
    if (void* const scream = ComponentNamed(actor, kWaveMember)) E::PlayAudioComponent(scream);
}

bool StepHeld() {
    TU::StepIs("f");
    if (!TU::Asked("hold", 60)) return false;
    Body h;
    FVector want{};
    // Started between the spawn and the drain, so that the state goes right behind the spawn.
    if (!FarSpot(3, want) || !Raise(kHound, want, h, &StartLoop)) return false;
    uint32_t sent = 0, plays = 0;
    TU::OnGT([&] {
        sent = StatOf(h.eid).messages;
        if (void* const actor = h.ref.Get()) plays = CountSent(h.eid, actor, Want::Plays);
    });
    if (!plays) {
        TU::Invalid("the host sent no playing sound behind the hound's spawn");
        return false;
    }
    if (!TU::Asked("release " + std::to_string(h.eid) + " " + std::to_string(sent), 180)) return false;
    Destroy(h);
    TU::StepPassed();
    return true;
}

}  // namespace

void RunHost() {
    if (!PS::Begin(TU::Tag()) || !ST::HostUp()) return;
    TU::OnGT([] { ListenSent(); });  // before any creature
    if (!ST::GuestAlive() || !ST::Night() || !TU::Asked("load", 180)) return;
    bool held = false;
    TU::OnGT([&] { held = ST::GuardSelf(true); });
    if (!held) TU::Invalid("startInvinc would not hold on the host");
    if (!held || !TU::Asked("guard", 60)) return;
    const bool passed = StepZombie() && StepHelmet() && StepHound() && StepOcta() && StepBirth() &&
                        StepRejoin() && StepHeld();
    RestoreWave();
    if (passed && TU::Asked("restore", 60)) TU::PassAll();
}

void RunAlone() {
    TU::StepIs("alone");
    if (!ST::HostUp()) return;
    bool ready = false;
    FVector want{};
    TU::OnGT([&] {
        void* const cls = ue_wrap::asset_load::LoadObjectByPath(kClass[kZombie].path);
        ready = cls && ListenAlone(cls) && ST::GuardSelf(true) &&
                ST::PlaceAhead(PL::Registry::Get().Local(), ST::kMeleeCm, want);
    });
    if (!ready) TU::Invalid("the zombie could not be staged beside the host");
    Body z;
    if (!ready || !Raise(kZombie, want, z)) return;
    const auto fighting = [&] {
        if (void* const actor = z.ref.Get()) ue_wrap::kismet_timer::Clear(actor, ST::kStuckTimer);
        return AloneCounts();
    };
    if (!TU::Poll("a sound of the zombie's own", 60, [&] { return fighting().seen > 0; })) {
        TU::Invalid("no audio component of the zombie started in 60 s");
        return;
    }
    // 20 s of its own shows: the window ends the run unless one is taken from it first.
    TU::Poll("20 s of the zombie's fight", 20,
             [&] { return fighting().marked > 0 || coop::npc_mirror_brain::HostRunBit() != 0; });
    Alone counts;
    uintptr_t bit = 0;
    TU::OnGT([&] {
        counts = AloneCounts();
        bit = coop::npc_mirror_brain::HostRunBit();
    });
    if (counts.marked || bit) {
        TU::Fail("with no guest the shows are armed=%d and %u of %u zombie sounds were in a marked run", bit ? 1 : 0,
                 counts.marked, counts.seen);
        return;
    }
    UE_LOGI("show: alone, %u zombie sounds, none marked, the shows never armed", counts.seen);
    TU::StepPassed();
    TU::PassAll();
}

void OnBoot() {
    if (coop::config::ResolveEnum(::coop::config_registry::rows::show_drill) != "off")
        coop::dev::presented_frame::Need("frame_gaps/show_drill");
}

DWORD WINAPI Thread(LPVOID) {
    const std::string arm = coop::config::ResolveEnum(::coop::config_registry::rows::show_drill);
    if (arm == "off") return 0;
    TU::Open(kTag, kTag);
    coop::dev::frame_gaps::Start();
    if (harness::autotest::IsClientRole()) {
        if (arm == "on") RunGuestSide();
    } else if (arm == "on") {
        RunHost();
    } else {
        RunAlone();
    }
    return 0;
}

}  // namespace coop::dev::show_drill
