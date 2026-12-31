// coop/shots/shot_show.cpp -- see coop/shots/shot_show.h.

#include "coop/shots/shot_show.h"
#include "shot_show_rpg.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/net_clock.h"
#include "coop/net/protocol.h"
#include "coop/player/hand_item.h"
#include "coop/player/players_registry.h"
#include "coop/player/roster_ledger.h"
#include "coop/shots/shot_copies.h"
#include "coop/shots/shot_counters.h"
#include "coop/shots/shot_hosted.h"
#include "coop/shots/shot_rows.h"

#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/sdk_profile_names.h"
#include "ue_wrap/core/trace.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/devices/fun_gun.h"

#include <cmath>
#include <cstdint>
#include <cstring>

namespace coop::shots::show {
namespace {

namespace R  = ue_wrap::reflection;
using ue_wrap::FRotator;
using ue_wrap::FVector;

// A beam asset that did not load is asked for again no sooner than this.
constexpr uint64_t kBeamRetryMs = 1000;
// The first lines of a session of each kind are said; every one is counted (shot_counters.h).
constexpr uint32_t kSaidCap = 20;
uint32_t           g_cosSaid   = 0;
uint32_t           g_noSndSaid = 0;
bool               g_audiosetSaid = false;

// The audio set's header is read off the mirror raw, so it is trusted only within this: the game's own sets hold a handful.
constexpr int32_t kAudioSetMax = 64;

// The newest spawning cue of each slot, by serial arithmetic (RFC 1982): the first of a slot always passes.
struct LastCue {
    bool     have = false;
    uint16_t seq  = 0;
};
coop::roster_ledger::PerSlotState<LastCue> g_last;

// ---- the cosmetic of a trace row ---------------------------------------------------------------------------------------

R::InstanceOffset g_flashOff{L"muzzleFlash"};
R::InstanceOffset g_setOff{L"audioset_bulletPrimary"};
R::InstanceOffset g_counterOff{L"audiosetCounter_bulletPrimary"};

// A TArray as the engine lays it out: the buffer, how many it holds and how many it has room for.
struct TArrayRaw {
    void*   data;
    int32_t num;
    int32_t max;
};
static_assert(sizeof(TArrayRaw) == 16, "TArray's layout");

bool ReadAt(void* obj, int32_t off, void* out, size_t size) {
    if (off < 0) return false;
    std::memcpy(out, static_cast<const uint8_t*>(obj) + off, size);
    return true;
}

// The muzzle flash the gun's own Blueprint spawns at its muzzle (prop_funGun, fireBulletPrimary's cosmetic tail), here on
// the mirror: its own flash asset on its own muzzle component. False when either is not there.
bool PlayMuzzle(void* mirror) {
    void* flash = nullptr;
    if (!ReadAt(mirror, g_flashOff.Of(mirror), &flash, sizeof(flash)) || !flash) return false;
    void* comp = ue_wrap::fun_gun::MuzzleComponent(mirror);
    if (!comp) return false;
    static void* s_statics = nullptr;
    if (!s_statics) s_statics = R::FindClassDefaultObject(ue_wrap::profile::name::GameplayStaticsClass);
    if (!s_statics) return false;
    void* fn = R::FindDispatchFunctionCached(R::ClassOf(s_statics), L"SpawnEmitterAttached");
    if (!fn) return false;
    ue_wrap::ParamFrame f(fn);
    if (!f.valid()) return false;
    const FVector  none{0.f, 0.f, 0.f};
    const FRotator noRot{};
    const FVector  one{1.f, 1.f, 1.f};
    f.Set<void*>(L"EmitterTemplate", flash);
    f.Set<void*>(L"AttachToComponent", comp);
    f.SetRaw(L"Location", &none, sizeof(none));
    f.SetRaw(L"Rotation", &noRot, sizeof(noRot));
    f.SetRaw(L"Scale", &one, sizeof(one));
    f.Set<uint8_t>(L"LocationType", 0);   // EAttachLocation::KeepRelativeOffset
    f.Set<bool>(L"bAutoDestroy", true);
    f.Set<uint8_t>(L"PoolingMethod", 0);  // EPSCPoolMethod::None
    f.Set<bool>(L"bAutoActivate", true);
    return ue_wrap::Call(s_statics, f);
}

// The shot's sound, as the gun's own Blueprint plays it: playSoundFromAudioset with the gun's own primary audio set and its
// counter, here the mirror's. The function takes both by reference; the call is made on copies of the array's header and the
// counter, and the counter it advanced is written back, so the next shot plays the next component of the set. An empty set
// is said and is the lead's to decide: the mirror's Blueprint may never have built it.
bool PlaySound(void* mirror) {
    TArrayRaw set{};
    int32_t   counter = 0;
    const int32_t counterOff = g_counterOff.Of(mirror);
    if (!ReadAt(mirror, g_setOff.Of(mirror), &set, sizeof(set)) || !ReadAt(mirror, counterOff, &counter, sizeof(counter)))
        return false;
    if (!g_audiosetSaid) {
        g_audiosetSaid = true;
        UE_LOGI("shots: cue sound audioset num=%d counter=%d class=%ls", static_cast<int>(set.num),
                static_cast<int>(counter), R::ClassNameOf(mirror).c_str());
    }
    // The header is the mirror's raw memory: it plays only when it counts something and is sound.
    const char* unusable = nullptr;
    if (!set.data || set.num <= 0)
        unusable = "mirror audioset empty";
    else if (set.num > set.max || set.max > kAudioSetMax)
        unusable = "mirror audioset header out of bounds";
    if (unusable) {
        ++detail::MutCounters().showNoSound;
        if (g_noSndSaid < kSaidCap) {
            ++g_noSndSaid;
            UE_LOGI("shots: cue sound unavailable (%s) num=%d max=%d", unusable, static_cast<int>(set.num),
                    static_cast<int>(set.max));
        }
        return false;
    }
    if (counter < 0 || counter >= set.num) counter = 0;
    void* fn = R::FindDispatchFunctionCached(R::ClassOf(mirror), L"playSoundFromAudioset");
    if (!fn) return false;
    ue_wrap::ParamFrame f(fn);
    if (!f.valid() || f.ParamOffset(L"audioSet") < 0 || f.ParamOffset(L"counter") < 0) return false;
    f.SetRaw(L"audioSet", &set, sizeof(set));
    f.Set<int32_t>(L"counter", counter);
    if (!ue_wrap::Call(mirror, f)) return false;
    const int32_t next = f.Get<int32_t>(L"counter");
    if (next >= 0 && next < set.num)
        std::memcpy(static_cast<uint8_t*>(mirror) + counterOff, &next, sizeof(next));
    return true;
}

// A trace row's cue: the muzzle and the sound on the shooter's hand mirror, or nothing when this peer holds none for the
// slot (it is the shooter's own, or the mirror has not spawned). An impact needs a surface this peer has not traced, and
// the game plays one only for an int_objects hit, so none is made.
// MTA CClientPlayer.cpp:278-293: a receiver re-fires the bullet from the synced start and end and so plays its impacts. Here
// only the muzzle and the sound are shown; the impact effects of a watcher's trace are a tracked follow-up.
void PlayHitscan(const coop::net::ShotCuePayload& p) {
    void* mirror = coop::hand_item::MirrorActorForSlot(p.slot);
    if (!mirror) {
        ++detail::MutCounters().showNoMirror;
        if (g_cosSaid < kSaidCap) {
            ++g_cosSaid;
            UE_LOGI("shots: show cosmetic shooter=%u seq=%u row=%u mirror=0", static_cast<unsigned>(p.slot),
                    static_cast<unsigned>(p.shotSeq), static_cast<unsigned>(p.row));
        }
        return;
    }
    const bool muzzle = PlayMuzzle(mirror);
    const bool sound  = PlaySound(mirror);
    ++detail::MutCounters().showCosmetic;
    if (muzzle) ++detail::MutCounters().showMuzzle;
    if (g_cosSaid < kSaidCap) {
        ++g_cosSaid;
        UE_LOGI("shots: show cosmetic shooter=%u seq=%u row=%u mirror=1 muzzle=%d sound=%d", static_cast<unsigned>(p.slot),
                static_cast<unsigned>(p.shotSeq), static_cast<unsigned>(p.row), muzzle ? 1 : 0, sound ? 1 : 0);
    }
}

}  // namespace

// Their fire body's cosmetic: eff_kavotiaShoot attached at the muzzle, its beam (emitter 5) to the first static or dynamic
// surface along the aim within 500 m, else the trace's end, as the body draws it (prop_funGun_kavotia / _igetis,
// fireBulletPrimary 14-17). False when the asset, the muzzle or a call did not resolve.
bool PlayBeam(void* gun, const float origin[3], const float dir[3]) {
    static const bool s_off = coop::config::ResolveFlag(coop::config_registry::rows::shots_beam_off);
    if (s_off) return false;   // the drill's red: no beam drawn
    // Held by slot and serial: the collector may take the asset with the last gun class that names it.
    static ue_wrap::CachedObjRef s_beam;
    static uint64_t s_beamRetryAt = 0;
    static bool s_beamSaid = false;
    if (const uint64_t now = coop::net::NowMs(); !s_beam.Alive() && now >= s_beamRetryAt) {
        s_beam.Set(ue_wrap::asset_load::LoadObjectByPath(L"/Game/particles/eff_kavotiaShoot.eff_kavotiaShoot"));
        if (!s_beam.Alive()) s_beamRetryAt = now + kBeamRetryMs;
    }
    void* const beam = s_beam.Get();
    if (!beam) {
        if (!s_beamSaid) UE_LOGW("shots: the fun guns' beam asset did not load -- their shots show no beam");
        s_beamSaid = true;
        return false;
    }
    void* const comp = ue_wrap::fun_gun::MuzzleComponent(gun);
    if (!comp) return false;
    const FVector from{origin[0], origin[1], origin[2]};
    const FVector to{origin[0] + dir[0] * 50000.f, origin[1] + dir[1] * 50000.f, origin[2] + dir[2] * 50000.f};
    ue_wrap::trace::Hit hit{};
    const FVector end = ue_wrap::trace::LineHitStatDyn(gun, from, to, &hit) && hit.blocked ? hit.point : to;
    static void* s_statics = nullptr;
    if (!s_statics) s_statics = R::FindClassDefaultObject(ue_wrap::profile::name::GameplayStaticsClass);
    ue_wrap::ParamFrame f(s_statics ? R::FindDispatchFunctionCached(R::ClassOf(s_statics), L"SpawnEmitterAttached") : nullptr);
    if (!f.valid()) return false;
    const FVector none{0.f, 0.f, 0.f}, one{1.f, 1.f, 1.f};
    const FRotator noRot{};
    f.Set<void*>(L"EmitterTemplate", beam);
    f.Set<void*>(L"AttachToComponent", comp);
    f.SetRaw(L"Location", &none, sizeof(none));
    f.SetRaw(L"Rotation", &noRot, sizeof(noRot));
    f.SetRaw(L"Scale", &one, sizeof(one));
    f.Set<uint8_t>(L"LocationType", 0);
    f.Set<bool>(L"bAutoDestroy", true);
    f.Set<uint8_t>(L"PoolingMethod", 0);
    f.Set<bool>(L"bAutoActivate", true);
    if (!ue_wrap::Call(s_statics, f)) return false;
    void* const psc = f.Get<void*>(L"ReturnValue");
    ue_wrap::ParamFrame t(psc ? R::FindDispatchFunctionCached(R::ClassOf(psc), L"SetBeamTargetPoint") : nullptr);
    const bool ok = t.valid() && t.Set<int32_t>(L"EmitterIndex", 5) && t.SetRaw(L"NewTargetPoint", &end, sizeof(end)) &&
                    t.Set<int32_t>(L"TargetIndex", 0) && ue_wrap::Call(psc, t);
    static uint32_t s_drawn = 0;
    if (ok && ++s_drawn <= 3)
        UE_LOGI("shots: a fun gun's beam drawn to (%.0f,%.0f,%.0f), %.0f cm (#%u)", end.X, end.Y, end.Z,
                std::sqrt((end.X - from.X) * (end.X - from.X) + (end.Y - from.Y) * (end.Y - from.Y) + (end.Z - from.Z) * (end.Z - from.Z)),
                s_drawn);
    return ok;
}

void OwnBeam(const Row& row, void* gun, const FVector& origin, const FVector& dir) {
    const float o[3] = {origin.X, origin.Y, origin.Z}, d[3] = {dir.X, dir.Y, dir.Z};
    if (row.beam && PlayBeam(gun, o, d)) ++detail::MutCounters().beamsOwn;
}

bool Play(const coop::net::ShotCuePayload& p) {
    const Row* row = FindRow(p.row);
    if (!row) return false;
    if (row->id == kRpgRow) return PlayRpg(p);
    if (p.flags & coop::net::kShotCueSpent) return copies::EndBySpent(p.slot, p.shotSeq);
    // A hosted shot's actor is the host's, mirrored where it is a world actor: its cue is the shooter's flash and sound, and
    // an item that is no gun (the sonic gun, the Erie hold) has neither, so its cue is counted and nothing is played.
    if (row->kind == Kind::Hosted && !row->heldIsGun) {
        ++detail::MutCounters().showCosmetic;
        return true;
    }
    if (row->kind == Kind::Hitscan || row->kind == Kind::Hosted) {
        PlayHitscan(p);
        // The fun guns' beam, which their body drew on the shooter's screen alone (Ghezra/Multivoid issue 78).
        if (row->beam && PlayBeam(coop::hand_item::MirrorActorForSlot(p.slot), p.origin, p.dir)) ++detail::MutCounters().beamsMirror;
        return true;
    }
    return RowHasShowCopy(*row) && copies::Spawn(p, *row);
}

const char* OnCue(const coop::net::ShotCuePayload& p) {
    if (p.slot == coop::players::Registry::Get().LocalPeerId()) {
        // The host's confirm of a dissolve row's shot, sent to its shooter with the cue (shot_cue.cpp): the shooter's held
        // local body is dissolved and no second copy is shown. Any other cue naming this peer is no peer's to send.
        const Row* own = FindRow(p.row);
        if (!own || own->hosted != HostedMode::Dissolve || (p.flags & coop::net::kShotCueSpent))
            return "ShotCue names this peer's own slot";
        ++detail::MutCounters().hostedConfirmsTaken;
        hosted::Confirm(p.shotSeq);
        return nullptr;
    }
    // A SPENT that finds no copy is no refusal. It is late when its shot's copy ended on its own (impact, life, silence, evicted) in the
    // last kLateSpentMs, the end it asks for having happened; else the shot had no copy to end (a sticky bomb's).
    if (p.flags & coop::net::kShotCueSpent) {
        if (!Play(p)) {
            if (copies::EndedRecently(p.slot, p.shotSeq))
                ++detail::MutCounters().spentLate;
            else
                ++detail::MutCounters().spentNoCopy;
        }
        return nullptr;
    }
    if (p.flags & coop::net::kShotCueRpgReplay) {
        Play(p);
        return nullptr;
    }
    LastCue& last = g_last[p.slot];
    if (last.have && static_cast<int16_t>(static_cast<uint16_t>(p.shotSeq - last.seq)) <= 0)
        return "ShotCue seq not newer than the slot's last";
    last.have = true;
    last.seq  = p.shotSeq;
    Play(p);
    return nullptr;
}

void OnWorldChange() {
    copies::OnWorldChange();
    rpg_cues::ClearAll();
    for (int slot = 0; slot < g_last.size(); ++slot) g_last[slot] = LastCue{};
}

void OnDisconnect() {
    const LaneCounters& lane = GetCounters();
    if (lane.showsSpawned || lane.showNoMirror || lane.showNoSound || lane.showUnsafe || lane.showFailed)
        UE_LOGI("shots: show end spawned=%llu ended=%llu ticked=%llu no_mirror=%llu no_sound=%llu unsafe=%llu failed=%llu "
                "spent_late=%llu spent_no_copy=%llu",
                static_cast<unsigned long long>(lane.showsSpawned), static_cast<unsigned long long>(lane.showsEnded),
                static_cast<unsigned long long>(lane.showTicked), static_cast<unsigned long long>(lane.showNoMirror),
                static_cast<unsigned long long>(lane.showNoSound), static_cast<unsigned long long>(lane.showUnsafe),
                static_cast<unsigned long long>(lane.showFailed), static_cast<unsigned long long>(lane.spentLate),
                static_cast<unsigned long long>(lane.spentNoCopy));
    copies::OnDisconnect();
    rpg_cues::ClearAll();
    for (int slot = 0; slot < g_last.size(); ++slot) g_last[slot] = LastCue{};
    g_cosSaid      = 0;
    g_noSndSaid    = 0;
    g_audiosetSaid = false;
}

}  // namespace coop::shots::show
