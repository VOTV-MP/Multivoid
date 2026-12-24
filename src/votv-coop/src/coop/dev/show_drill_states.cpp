// coop/dev/show_drill_states.cpp -- the host's steps of the creature shows' drill that judge what a creature holds, not
// what it did: a joiner reads it after a rejoin, and a guest that could not spawn its copy yet is given it at the bind.
// Every wait ends on an event; a bound says INVALID.

#include "drill_creature_stage.h"  // the stage of the creature drills (src-local)
#include "drill_turns.h"           // the two-peer turns (src-local)
#include "show_drill_internal.h"

#include "harness/autotest.h"
#include "harness/session_runtime.h"

#include "coop/creatures/creature_show_table.h"
#include "coop/element/registry.h"
#include "coop/net/session.h"

#include "ue_wrap/core/component_calls.h"
#include "ue_wrap/core/gc_pin.h"
#include "ue_wrap/core/kismet_timer.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_path.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/creature_presenter.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_component.h"

#include <cwctype>
#include <string>

namespace coop::dev::show_drill {
namespace {

namespace TU = coop::dev::drill_turns;
namespace ST = coop::dev::drill_stage;
namespace PS = harness::autotest::peer_signal;
namespace T  = coop::creature_show_table;
namespace E  = ue_wrap::engine;
namespace R  = ue_wrap::reflection;
namespace CP = ue_wrap::creature_presenter;
using ue_wrap::FVector;

constexpr wchar_t kWaveMember[] = L"scr";  // the hound's scream component
constexpr float kHeldRate = 0.25f;         // of the montage that goes on while its copy waits
constexpr float kHeldSeconds = 1.2f;       // of its own time, before the copy may be born

ue_wrap::GcPin g_wave;  // the sound set to loop, pinned while it is
bool g_waveWas = false;

}  // namespace

// ---- e: a joiner's states ----

namespace {

// The zombie's one montage of its attacks and flinches, from its class's list; null when it has none. Game thread.
void* AttackMontage(void* zombie) {
    const T::Lists* const lists = zombie ? T::Of(R::ClassOf(zombie)) : nullptr;
    for (size_t i = 0; lists && i < lists->assets.size(); ++i) {
        std::wstring path = lists->assets[i].path;
        for (wchar_t& c : path) c = static_cast<wchar_t>(std::towlower(c));
        if (lists->assets[i].kind == T::AssetKind::Montage && path.find(L"attack") != std::wstring::npos)
            return lists->assets[i].object;
    }
    return nullptr;
}

// The hound's scream set to loop and started, hidden; the zombie's attack montage, very slow; both outside any run.
bool GiveStates(const Body& hound, const Body& zombie, std::string& wavePath) {
    bool given = false;
    TU::OnGT([&] {
        void* const h = hound.ref.Get();
        void* const z = zombie.ref.Get();
        void* const scream = ComponentNamed(h, kWaveMember);
        void* const sound = scream ? CP::AudioSound(scream) : nullptr;
        void* const mesh = ComponentNamed(z, L"Mesh");
        void* const montage = AttackMontage(z);
        if (!sound || !mesh || !montage || !SetLooping(sound, true, &g_waveWas)) return;
        if (!g_wave.Pin(sound)) return;
        wavePath = Narrow(ue_wrap::object_path::Of(sound));
        given = ue_wrap::component_calls::SetPitchMultiplier(scream, kWavePitch) && E::PlayAudioComponent(scream) &&
                CP::PlayMontage(mesh, montage, 0.02f, 0.f, CP::MontageSectionName(montage, 0)) &&
                E::SetActorHiddenInGame(h, true);
    });
    if (!given) TU::Invalid("the hound's loop or the zombie's montage could not be started");
    return given;
}

}  // namespace

void RestoreWave() {
    TU::OnGT([] {
        if (!g_wave.Held()) return;
        SetLooping(g_wave.Raw(), g_waveWas, nullptr);
        g_wave.Release();
    });
}

namespace {

bool Rejoined() {
    if (!TU::Asked("rejoin", 60)) return false;
    if (!TU::Poll("the guest to leave", 300, [] { return !harness::session_runtime::Session().IsSlotWorldReady(1); })) {
        TU::Invalid("the guest never left (the rig's --rejoin)");
        return false;
    }
    if (!ST::GuestAlive()) return false;
    return TU::Asked("guard", 900);  // answered by the new life once its join is done
}

// The number the host knows the body by now: it numbers its creatures anew once the last guest has left. False with
// none. Game thread.
bool Renumber(Body& b) {
    const auto eid = coop::element::Registry::Get().EidForActor(b.ref.Get());
    if (eid == coop::element::kInvalidId) return false;
    UE_LOGI("show: eid=%u is eid=%u since the rejoin", b.eid, static_cast<uint32_t>(eid));
    b.eid = static_cast<uint32_t>(eid);
    return true;
}

}  // namespace

bool StepRejoin() {
    TU::StepIs("e");
    Body hound, zombie;
    FVector houndAt{}, zombieAt{};
    if (!FarSpot(1, houndAt) || !RaiseIdle(kHound, houndAt, hound)) return false;
    if (!FarSpot(2, zombieAt) || !RaiseIdle(kZombie, zombieAt, zombie) || !Seen(hound) || !Seen(zombie)) return false;
    std::string wavePath;
    if (!GiveStates(hound, zombie, wavePath)) return false;
    if (!TU::Poll("the hidden hound's look to be sent", 30,
                  [&] { return LastLook(hound.eid, hound.cls, Shown::Hidden) == 1; })) {
        TU::Invalid("no hidden look was sent for the hound");
        return false;
    }
    PS::Mark(kWaveMark, wavePath);
    if (!Rejoined()) return false;

    bool playing = false, montage = false, hidden = false;
    int section = -1;
    float position = 0.f;
    SentStat h, z;
    uint32_t houndActs = 0, zombieActs = 0;
    bool numbered = false;
    std::string acts;
    TU::OnGT([&] {
        houndActs = StatOf(hound.eid).outside - hound.born;
        zombieActs = StatOf(zombie.eid).outside - zombie.born;
        acts = SaySent(hound.eid, hound.cls) + " | " + SaySent(zombie.eid, zombie.cls);
        const uint32_t houndWas = hound.eid, zombieWas = zombie.eid;
        numbered = Renumber(hound) && Renumber(zombie);
        if (!numbered) return;
        void* const actor = hound.ref.Get();
        void* const scream = ComponentNamed(actor, kWaveMember);
        playing = scream && E::IsAudioComponentPlaying(scream);
        montage = ReadMontage(ComponentNamed(zombie.ref.Get(), L"Mesh"), section, position);
        if (!ReadHidden(actor, hidden)) hidden = false;
        h = StatOf(hound.eid);
        z = StatOf(zombie.eid);
        if (hound.eid != houndWas) houndActs += h.outside;
        if (zombie.eid != zombieWas) zombieActs += z.outside;
        acts += " | since: " + SaySent(hound.eid, hound.cls) + " | " + SaySent(zombie.eid, zombie.cls);
    });
    if (!numbered) {
        TU::Invalid("an idle body has no number on the host after the rejoin");
        return false;
    }
    if (!playing || !montage || !hidden) {
        TU::Invalid("on the host itself: the loop plays %d, the montage plays %d, the hound is hidden %d",
                    playing ? 1 : 0, montage ? 1 : 0, hidden ? 1 : 0);
        return false;
    }
    if (houndActs || zombieActs) {
        UE_LOGI("show: the idle hound and zombie sent: %s", acts.c_str());
        TU::Invalid("an idle body acted: %u sends of the hound's, %u of the zombie's", houndActs, zombieActs);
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

namespace {

void StartLoop(void* actor) {
    void* const scream = ComponentNamed(actor, kWaveMember);
    if (scream && ue_wrap::component_calls::SetPitchMultiplier(scream, kWavePitch)) E::PlayAudioComponent(scream);
}

}  // namespace

bool StepHeld() {
    TU::StepIs("f");
    if (!TU::Asked("hold " + std::to_string(kHound), 60)) return false;
    Body h;
    FVector want{};
    // Started between the spawn and the drain, so that the state goes right behind the spawn.
    if (!FarSpot(3, want) || !RaiseIdle(kHound, want, h, &StartLoop)) return false;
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


// ---- g: a montage held for a copy that is not there yet ----

namespace {

void StartLong(void* zombie) {
    void* const montage = AttackMontage(zombie);
    void* const mesh = ComponentNamed(zombie, L"Mesh");
    if (montage && mesh) CP::PlayMontage(mesh, montage, kHeldRate, 0.f, CP::MontageSectionName(montage, 0));
}

// The shortest flinch of the same montage, at its own speed: over long before the copy may be born.
void StartFlinch(void* zombie) {
    void* const montage = AttackMontage(zombie);
    void* const mesh = ComponentNamed(zombie, L"Mesh");
    int shortest = -1;
    float best = 0.f, from = 0.f, start = 0.f, end = 0.f;
    for (int i = 0; montage && CP::MontageSectionSpan(montage, i, start, end); ++i) {
        const std::wstring name = R::ToString(CP::MontageSectionName(montage, i));
        if (name.find(L"pain") == std::wstring::npos || (shortest >= 0 && end - start >= best)) continue;
        shortest = i;
        best = end - start;
        from = start;
    }
    if (mesh && shortest >= 0) CP::PlayMontage(mesh, montage, 1.f, from, CP::MontageSectionName(montage, shortest));
}

}  // namespace

bool StepHeldMontages() {
    TU::StepIs("g");
    if (!TU::Asked("hold " + std::to_string(kZombie), 60)) return false;
    Body going, over;
    FVector goingAt{}, overAt{};
    // Each started between the spawn and the drain, so that its state goes right behind the spawn.
    if (!FarSpot(4, goingAt) || !RaiseIdle(kZombie, goingAt, going, &StartLong)) return false;
    if (!FarSpot(5, overAt) || !RaiseIdle(kZombie, overAt, over, &StartFlinch)) return false;
    float sentAt = -1.f, flinchAt = -1.f;
    TU::OnGT([&] {
        sentAt = StatOf(going.eid).montageAt;
        flinchAt = StatOf(over.eid).montageAt;
    });
    if (sentAt < 0.f || flinchAt < 0.f) {
        TU::Invalid("the host sent no montage behind a zombie's spawn");
        return false;
    }

    int section = -1;
    float position = 0.f;
    if (!TU::Poll("the host's flinch to end and its long montage to go on", 30, [&] {
            void* const a = going.ref.Get();
            void* const b = over.ref.Get();
            if (!a || !b) return false;
            ue_wrap::kismet_timer::Clear(a, ST::kStuckTimer);
            ue_wrap::kismet_timer::Clear(b, ST::kStuckTimer);
            void* const flinching = ComponentNamed(b, L"Mesh");
            int other = -1;
            float at = 0.f;
            return flinching && !ReadMontage(flinching, other, at) &&
                   ReadMontage(ComponentNamed(a, L"Mesh"), section, position) && position >= sentAt + kHeldSeconds;
        })) {
        TU::Invalid("on the host the flinch did not end with the long montage %.1f s further", kHeldSeconds);
        return false;
    }
    uint32_t goingSent = 0, overSent = 0, goingMontages = 0, overMontages = 0;
    TU::OnGT([&] {
        goingSent = StatOf(going.eid).messages;
        overSent = StatOf(over.eid).messages;
        if (void* const a = going.ref.Get()) goingMontages = CountSent(going.eid, a, Want::AnyMontage);
        if (void* const b = over.ref.Get()) overMontages = CountSent(over.eid, b, Want::AnyMontage);
    });
    if (goingMontages != 1 || overMontages != 1) {
        TU::Invalid("an idle zombie played a montage of its own: %u and %u were sent", goingMontages, overMontages);
        return false;
    }
    UE_LOGI("show: on the host the long montage stands at section %d %.2f s, the flinch has ended", section, position);
    const std::string command = "montages " + std::to_string(going.eid) + " " + std::to_string(goingSent) + " " +
                                std::to_string(over.eid) + " " + std::to_string(overSent) + " " +
                                std::to_string(section) + " " + std::to_string(position);
    if (!TU::Asked(command, 180)) return false;
    Destroy(going);
    Destroy(over);
    TU::StepPassed();
    return true;
}

}  // namespace coop::dev::show_drill
