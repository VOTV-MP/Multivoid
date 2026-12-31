// coop/world/sound_relay.cpp -- see coop/world/sound_relay.h.

#include "coop/world/sound_relay.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"  // the sound drill's red arm of the send
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/props/prop_sound.h"        // the near falloff, and ScopedSuppress2D::PlaceAt
#include "coop/requester_feedback/requester_feedback.h"  // a guest's act the host runs is not the host's own sound
#include "coop/world/sound_catalog.h"
#include "coop/world/sound_judge.h"

#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_path.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/core/ufunction_hook.h"
#include "ue_wrap/devices/grime.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_audio.h"
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/facts/function_row.h"

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace coop::sound_relay {
namespace {

namespace R = ue_wrap::reflection;
namespace H = ue_wrap::ufunction_hook;
namespace N = coop::net;
namespace C = coop::sound_catalog;
using Verdict = ue_wrap::script_gate::Verdict;

UE_FACT_FN(kRowPlaySoundAt, "sound_relay", L"GameplayStatics", L"PlaySoundAtLocation", Dispatch);
UE_FACT_FN(kRowPlaySound2D, "sound_relay", L"GameplayStatics", L"PlaySound2D", Dispatch);
// A trampoline throws the player that lands on it and plays its own spring, an audio component's Play no hook here sees; the
// landing runs on the player's machine alone.
UE_FACT_FN(kRowLandedOn, "sound_relay", L"prop_trampoline_C", L"landedOn", Declared);
constexpr int kLandedTag = 0x53524C44;  // 'SRLD'

constexpr uint64_t kRepeatSayMs = 10000;  // how often a repeating line is said

// The Blueprint functions whose sounds are relayed, with the class that declares each. kOwnPlayer: sent by the machine
// whose own player ran it, either role. kHostWorld: an actor that lives on the host alone, sent by the host. kGrime: a
// grime decal's own clean sound, sent by the machine that cleaned it -- grime_C::clean runs only where a sponge, a mop or a
// cleaner scrubbed it (another peer takes the clean's dirt from coop/interactables/grime_sync, not from clean). `bit` is
// the sound table's name for the caller: the sound it plays must allow it.
enum class From : uint8_t { kOwnPlayer, kHostWorld, kGrime };
struct Caller {
    const wchar_t* cls;
    const wchar_t* fn;
    From from;
    uint16_t bit;
};
constexpr Caller kCallers[] = {
    {L"mainPlayer_C", L"attack", From::kOwnPlayer, C::kAttack},   // a melee hit's impact sound
    {L"kocker_C", L"knock", From::kHostWorld, C::kKnock},         // the vent knocker's knocks (Ghezra/Multivoid#39)
    // The wandering church's bells (Ghezra/Multivoid#39): `bell` only calls the ubergraph at its bell entry, and the
    // ubergraph holds every PlaySoundAtLocation of the chime, so that is the frame the call is seen from.
    {L"church_C", L"ExecuteUbergraph_church", From::kHostWorld, C::kBell},
    {L"grime_C", L"ExecuteUbergraph_grime", From::kGrime, C::kGrime},   // a scrubbed decal's squelch (its clean's Sound)
    // The sparks a lightning analyzer throws over its point before it strikes; the host's roll bears it.
    {L"lightningHeightAnalyzer_C", L"ExecuteUbergraph_lightningHeightAnalyzer", From::kHostWorld, C::kSpark},
    // The small fireball of an evil Erie hold's swing (coop/shots/shot_hosted), where it strikes on the host.
    {L"fireball_mini_C", L"ExecuteUbergraph_fireball_mini", From::kHostWorld, C::kIgnite},
    // The thud of a thing the following Ariral threw, on the player it crosses: the host's trace alone.
    {L"propThrown_C", L"ExecuteUbergraph_propThrown", From::kHostWorld, C::kThrown},
};
constexpr int kCallerCount = static_cast<int>(sizeof(kCallers) / sizeof(kCallers[0]));

std::atomic<N::Session*> g_session{nullptr};
void* g_fn = nullptr;
bool g_installFailed = false;
bool g_armed = false;
int32_t g_offSound = -1, g_offLoc = -1, g_offVol = -1, g_offPitch = -1;
// The function found for each listed caller, and the functions judged not to be one, each with its SlotId: a class's
// functions die with it (the church's ubergraph goes when the world is loaded anew) and another takes the address.
struct Listed {
    void* fn = nullptr;
    R::SlotId slot;
};
Listed g_callerFn[kCallerCount];
std::unordered_map<void*, R::SlotId> g_notCaller;
bool g_cancelSaid[kCallerCount] = {};
bool g_notReadySaid = false;
Counts g_counts;
uint64_t g_nextRefusalSayMs[static_cast<int>(Refusal::kCount)] = {};
std::unordered_set<std::wstring> g_uncataloguedSaid;
std::unordered_set<std::wstring> g_loadFailedSaid;
std::unordered_map<std::wstring, ue_wrap::CachedObjRef> g_assets;   // path -> the loaded asset

bool SendOff() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::sound_send_off);
    return s;
}

// The strike drill's red arm: a lightning analyzer's sparks are not sent.
bool SparksOff() {
    static const bool s = coop::config::ResolveEnum(::coop::config_registry::rows::strike_red) == "no_sparks";
    return s;
}

// The asset at `path`, loaded on first use and again when the engine has let it go. A path that does not load is said once.
void* Asset(const wchar_t* path) {
    ue_wrap::CachedObjRef& ref = g_assets[path];
    if (void* const o = ref.Get()) return o;
    void* const o = ue_wrap::asset_load::LoadObjectByPath(path);
    ref.Set(o);
    if (!o && g_loadFailedSaid.insert(path).second) UE_LOGW("sound_relay: '%ls' did not load -- not played", path);
    return o;
}

// The listed caller's index, or -1.
// Every Blueprint's PlaySoundAtLocation reaches the hook, so a function judged not to be a listed caller is remembered: a
// later call from it costs a hash lookup and a slot compare, not the name renders.
int CallerIndex(void* caller) {
    if (!caller) return -1;
    for (int i = 0; i < kCallerCount; ++i)
        if (g_callerFn[i].fn == caller && R::IsSlotStill(caller, g_callerFn[i].slot)) return i;
    const auto judged = g_notCaller.find(caller);
    if (judged != g_notCaller.end()) {
        if (R::IsSlotStill(caller, judged->second)) return -1;
        g_notCaller.erase(judged);
    }
    void* const owner = R::OuterOf(caller);
    for (int i = 0; i < kCallerCount; ++i) {
        if (owner && R::NameEquals(R::NameOf(caller), kCallers[i].fn) && R::NameEquals(R::NameOf(owner), kCallers[i].cls)) {
            g_callerFn[i] = {caller, R::SlotOf(caller)};
            UE_LOGI("sound_relay: %ls::%ls's sounds are relayed", kCallers[i].cls, kCallers[i].fn);
            return i;
        }
    }
    g_notCaller[caller] = R::SlotOf(caller);
    return -1;
}

// An analyzer throws fifty sparks in seven seconds, and no receiver can tell one analyzer's from another's, so each
// per-sound line of an entry a spark may play is said at most every kRepeatSayMs, the rest counted.
struct Repeat {
    uint64_t nextMs = 0;
    unsigned held = 0;
};
Repeat g_sparkPlayedHere, g_sparkSent, g_sparkPlayed;

// Whether to say `entry`'s line now; `held` is how many went unsaid since the last one said.
bool SayNow(const C::Entry& entry, Repeat& r, unsigned& held) {
    held = 0;
    if (!(entry.callers & C::kSpark)) return true;
    const uint64_t now = ::GetTickCount64();
    if (now < r.nextMs) {
        ++r.held;
        return false;
    }
    r.nextMs = now + kRepeatSayMs;
    held = r.held;
    r.held = 0;
    return true;
}

// Counts a refusal and says it, the first of its kind at once and then at most every kRepeatSayMs.
void Refuse(int senderSlot, Refusal why, unsigned index) {
    const int w = static_cast<int>(why);
    ++g_counts.refused[w];
    const uint64_t now = ::GetTickCount64();
    if (now < g_nextRefusalSayMs[w]) return;
    g_nextRefusalSayMs[w] = now + kRepeatSayMs;
    UE_LOGI("sound_relay: refused %s -- slot %d's sound index %u (%u so far)", RefusalName(why), senderSlot, index,
            g_counts.refused[w]);
}

// True when the table does not hold the sound for that caller (said once per path); the caller may then skip it by name.
bool SendSound(N::Session& s, void* sound, uint16_t bit, const float at[3], float volume, float pitch, const wchar_t* cls,
               const wchar_t* fn);

Verdict OnPlaySoundAtPre(void* /*context*/, void* source, const uint8_t* parms) {
    const int i = CallerIndex(H::CurrentCallerFrame().function);
    if (i < 0) return Verdict::Run;
    N::Session* const s = g_session.load(std::memory_order_acquire);
    if (!s || !s->connected() || !source) return Verdict::Run;
    // The host's world plays its sounds on the host alone, and the host's relayed copy is the one every client hears: a
    // client's own copy of such an actor (the church is a level actor) plays nothing.
    if (kCallers[i].from == From::kHostWorld && s->role() == N::Role::Client) {
        if (!g_cancelSaid[i]) {
            g_cancelSaid[i] = true;
            UE_LOGI("sound_relay: this client's %ls::%ls sounds are cancelled -- the host's relayed sound is the one it hears",
                    kCallers[i].cls, kCallers[i].fn);
        }
        return Verdict::Cancel;
    }
    const From from = kCallers[i].from;
    if (from == From::kOwnPlayer ? source != coop::players::Registry::Get().Local()
        : from == From::kGrime   ? !ue_wrap::grime::IsGrime(source)
                                 : s->role() != N::Role::Host)
        return Verdict::Run;
    void* const sound = *reinterpret_cast<void* const*>(parms + g_offSound);
    if (!sound) return Verdict::Run;
    float at[3];
    std::memcpy(at, parms + g_offLoc, sizeof(at));
    SendSound(*s, sound, kCallers[i].bit, at, g_offVol >= 0 ? *reinterpret_cast<const float*>(parms + g_offVol) : 1.f,
              g_offPitch >= 0 ? *reinterpret_cast<const float*>(parms + g_offPitch) : 1.f, kCallers[i].cls,
              kCallers[i].fn);
    return Verdict::Run;
}

// A sound this machine played for a listed caller, sent by its index when the table holds it for that caller.
bool SendSound(N::Session& s, void* sound, uint16_t bit, const float at[3], float volume, float pitch, const wchar_t* cls,
               const wchar_t* fn) {
    // Until this peer's table is built it sends nothing (the next sound tries again), and says so once.
    if (!C::Ready()) {
        ++g_counts.notReadyHere;
        if (!g_notReadySaid) {
            g_notReadySaid = true;
            UE_LOGI("sound_relay: catalogue not ready -- this peer sends no sound until its table builds (said once)");
        }
        return false;
    }
    const std::wstring path = ue_wrap::object_path::Of(sound);
    const uint16_t index = C::IndexOf(path);
    const C::Entry* const entry = C::Find(index);
    if (!entry || !(entry->callers & bit)) {
        ++g_counts.notCatalogued;
        // A body's steps and controls and a safe door's swing are left out on purpose (the door's opening is the host's to
        // run): not gaps in the table.
        if (bit != C::kBody && bit != C::kDevice && g_uncataloguedSaid.insert(path).second)
            UE_LOGW("sound_relay: not catalogued: %ls from %ls::%ls is not in the sound table for that caller -- it is not "
                    "relayed", path.c_str(), cls, fn);
        return true;
    }
    ++g_counts.playedHere;
    g_counts.lastPlayedHere = index;
    unsigned held = 0;
    if (SayNow(*entry, g_sparkPlayedHere, held))
        UE_LOGI("sound_relay: played here index %u '%ls' (%u unsaid before it)", static_cast<unsigned>(index),
                path.c_str(), held);
    if (SendOff()) {
        UE_LOGI("sound_relay: sound_send_off: index %u is not sent", static_cast<unsigned>(index));
        return false;
    }
    if (SparksOff() && (entry->callers & C::kSpark)) return false;
    N::SoundAtPayload p{};
    p.sound = index;
    std::memcpy(p.loc, at, sizeof(p.loc));
    p.volume = volume;
    p.pitch = pitch;
    p.catalogue = C::Digest();
    s.SendReliable(N::ReliableKind::SoundAt, &p, sizeof(p));
    ++g_counts.sent;
    if (SayNow(*entry, g_sparkSent, held))
        UE_LOGI("sound_relay: sent index %u at (%.0f,%.0f,%.0f) (%u unsaid before it)", static_cast<unsigned>(index),
                p.loc[0], p.loc[1], p.loc[2], held);
    return false;
}

// A 2D sound (GameplayStatics::PlaySound2D) is heard by this machine's player alone, wherever it is. The item in this player's
// hand plays its use's sounds so (the mop's and the sponge's dip, a bucket's scoop, its water thrown out, its fuel poured, an
// effect item's fire sound), so another player never heard them. One the hand's item plays goes out placed at this player, by its
// index, when the table holds it for a hand item; the receiver plays it with the entry's attenuation (att_default, which
// the items' own placed sounds use), or with the near falloff for a small sound. This player's body plays a fall, a hurt, a
// drowning breath and a burn so, and those go out the same way, as the table's kBody. A vein or a crystal this player mines,
// a safe's dial it turns and a salt lamp it licks play so too, and theirs go out placed at the thing itself, or at this player when its last
// blow destroyed it.
void* g_fn2D = nullptr;
bool g_armed2D = false, g_install2DFailed = false;
int32_t g_off2DSound = -1, g_off2DVol = -1, g_off2DPitch = -1;

// A held item and the body (its steps) play the same few 2D sounds again and again, most of them none of the table's: the
// ones the table did not hold for that caller are kept by the caller's bit, the sound and its name, so the path is built
// once for each, not on every play.
struct NotListed {
    void* sound = nullptr;
    R::FName name{};
    uint16_t bit = 0;
};
constexpr int kNotListedKept = 32;
NotListed g_notListed[kNotListedKept];
int g_notListedNext = 0;

bool KnownNotListed(void* sound, const R::FName& name, uint16_t bit) {
    for (const NotListed& n : g_notListed)
        if (n.sound == sound && n.bit == bit && n.name.ComparisonIndex == name.ComparisonIndex && n.name.Number == name.Number)
            return true;
    return false;
}

ue_wrap::CachedObjRef g_watched2D;   // [dev] Watch2D's actor
int g_suppress2DDepth = 0;       // ScopedSuppress2D's live count (game thread)
int g_suppress2DCancelled = 0;   // 2D sounds cancelled under it, since the process began

// The 2D sounds cancelled under a scope, kept so the scope's owner can play them at a place. A replay plays a handful at
// most; one past the cap is cancelled and not kept.
struct CancelledSound {
    void* sound;
    float volume;
    float pitch;
};
constexpr int kKeptCancelled = 8;
CancelledSound g_kept[kKeptCancelled];
int g_keptCount = 0;

// The classes whose 2D sounds are of this player's own work on them (the table's kDevice sounds). Their names are made
// once: every 2D sound this player hears is asked.
struct DeviceClass {
    const wchar_t* name;
    R::FName fname;
};
DeviceClass g_deviceClasses[] = {
    {L"prop_coalVein_C", {}},
    {L"prop_radCrystal_C", {}},
    {L"prop_radCrystal_quartz_C", {}},
    {L"prop_safeDoor_C", {}},
    {L"prop_saltLamp_C", {}},
};
bool g_deviceNamesResolved = false;

bool IsDevice(void* source) {
    if (!g_deviceNamesResolved) {
        for (DeviceClass& c : g_deviceClasses) {
            c.fname = ue_wrap::fname_utils::StringToFName(c.name);
            if (c.fname.ComparisonIndex == 0 && c.fname.Number == 0) return false;
        }
        g_deviceNamesResolved = true;
    }
    const R::FName& n = R::NameOf(R::ClassOf(source));
    for (const DeviceClass& c : g_deviceClasses)
        if (n.ComparisonIndex == c.fname.ComparisonIndex && n.Number == c.fname.Number) return true;
    return false;
}

// Whose 2D sound this is: this player's body, the item in its hand, or a thing it works on; 0 for any other.
uint16_t CallerOf2D(void* me, void* source) {
    if (source == me) return C::kBody;   // a puppet is a mainPlayer_C too, and is never this machine's player
    ue_wrap::engine::MainPlayerGrabState gs{};
    if (ue_wrap::engine::ReadMainPlayerGrabState(me, gs) && gs.holdingActor == source) return C::kHand;
    return IsDevice(source) ? C::kDevice : 0;
}

// Actors whose 2D sounds are another player's (Mute2DFrom), each with its slot, so a new object at the address is not it.
struct Muted {
    void* actor;
    R::SlotId id;
};
std::vector<Muted> g_muted;

bool IsMuted(void* source) {
    if (g_muted.empty() || !source) return false;
    std::erase_if(g_muted, [](const Muted& m) { return !R::IsLiveAt(m.actor, m.id); });
    return std::any_of(g_muted.begin(), g_muted.end(), [&](const Muted& m) { return m.actor == source; });
}

Verdict OnPlaySound2DPre(void* /*context*/, void* source, const uint8_t* parms) {
    if (IsMuted(source)) return Verdict::Cancel;
    if (g_suppress2DDepth > 0) {
        ++g_suppress2DCancelled;
        void* const sound = g_off2DSound >= 0 ? *reinterpret_cast<void* const*>(parms + g_off2DSound) : nullptr;
        if (sound && g_keptCount < kKeptCancelled)
            g_kept[g_keptCount++] = {sound, g_off2DVol >= 0 ? *reinterpret_cast<const float*>(parms + g_off2DVol) : 1.f,
                                     g_off2DPitch >= 0 ? *reinterpret_cast<const float*>(parms + g_off2DPitch) : 1.f};
        return Verdict::Cancel;
    }
    if (source && source == g_watched2D.Get()) ++g_counts.watchedInEar;
    // Inside a requester_feedback::Scope the sound is of a guest's act the host runs: that lane sends it to the asker.
    if (coop::requester_feedback::CurrentSlot() != 0xFF) return Verdict::Run;
    N::Session* const s = g_session.load(std::memory_order_acquire);
    if (!s || !s->connected() || !source) return Verdict::Run;
    void* const me = coop::players::Registry::Get().Local();
    if (!me) return Verdict::Run;
    const uint16_t bit = CallerOf2D(me, source);
    if (!bit) return Verdict::Run;
    void* const sound = *reinterpret_cast<void* const*>(parms + g_off2DSound);
    if (!sound) return Verdict::Run;
    // Asked before the place is read, an engine call: the player's own steps end here.
    const R::FName name = R::NameOf(sound);
    if (KnownNotListed(sound, name, bit)) return Verdict::Run;
    ue_wrap::FVector where{};
    // A device's sound is placed at the device, or at this player when the device's place does not read.
    if ((bit != C::kDevice || !ue_wrap::engine::TryGetActorLocation(source, where)) &&
        !ue_wrap::engine::TryGetActorLocation(me, where))
        return Verdict::Run;
    const float at[3] = {where.X, where.Y, where.Z};
    if (SendSound(*s, sound, bit, at, g_off2DVol >= 0 ? *reinterpret_cast<const float*>(parms + g_off2DVol) : 1.f,
                  g_off2DPitch >= 0 ? *reinterpret_cast<const float*>(parms + g_off2DPitch) : 1.f,
                  bit == C::kBody ? L"(the body)" : bit == C::kHand ? L"(the hand's item)" : L"(a device)", L"PlaySound2D")) {
        g_notListed[g_notListedNext] = {sound, name, bit};
        g_notListedNext = (g_notListedNext + 1) % kNotListedKept;
    }
    return Verdict::Run;
}

// The spring's last test, the speed of the fall, is a local of the body: true, the player was thrown.
void OnLandedOnPost(const ue_wrap::script_gate::Call& c) {
    static R::ParamOffset s_player(L"player");
    static R::LocalOffset s_thrown(L"CallFunc_Greater_FloatFloat_ReturnValue");
    N::Session* const s = g_session.load(std::memory_order_acquire);
    void* const me = coop::players::Registry::Get().Local();
    const int32_t who = s_player.Of(c.function), thrown = s_thrown.Of(c.function);
    ue_wrap::FVector where{};
    if (!s || !s->connected() || !me || !c.object || who < 0 || thrown < 0 || !c.locals[thrown] ||
        *reinterpret_cast<void* const*>(c.locals + who) != me || !ue_wrap::engine::TryGetActorLocation(c.object, where))
        return;
    const float at[3] = {where.X, where.Y, where.Z};
    if (void* const boing = Asset(C::kSpringPath)) SendSound(*s, boing, C::kDevice, at, 1.f, 1.f, L"prop_trampoline_C", L"landedOn");
}

void Install2DHook() {
    if (g_fn2D || g_install2DFailed) return;
    const ue_wrap::facts::Resolved fn = ue_wrap::facts::Resolve(kRowPlaySound2D);
    if (!fn) return;
    g_off2DSound = R::FindParamOffset(fn.Fn(), L"Sound");
    g_off2DVol = R::FindParamOffset(fn.Fn(), L"VolumeMultiplier");
    g_off2DPitch = R::FindParamOffset(fn.Fn(), L"PitchMultiplier");
    if (g_off2DSound < 0 || !H::InstallPreHook(fn, &OnPlaySound2DPre, /*armed=*/false)) {
        g_install2DFailed = true;
        UE_LOGE("sound_relay: no pre hook on PlaySound2D (Sound %d) -- a hand item's sounds are not relayed", g_off2DSound);
        return;
    }
    g_fn2D = fn.Fn();
}

void InstallHook() {
    if (g_fn || g_installFailed) return;
    const ue_wrap::facts::Resolved fn = ue_wrap::facts::Resolve(kRowPlaySoundAt);
    if (!fn) return;
    g_offSound = R::FindParamOffset(fn.Fn(), L"Sound");
    g_offLoc = R::FindParamOffset(fn.Fn(), L"Location");
    g_offVol = R::FindParamOffset(fn.Fn(), L"VolumeMultiplier");
    g_offPitch = R::FindParamOffset(fn.Fn(), L"PitchMultiplier");
    if (g_offSound < 0 || g_offLoc < 0 || !H::InstallPreHook(fn, &OnPlaySoundAtPre, /*armed=*/false)) {
        g_installFailed = true;
        UE_LOGE("sound_relay: no pre hook on PlaySoundAtLocation (Sound %d, Location %d) -- no sound is relayed", g_offSound,
                g_offLoc);
        return;
    }
    g_fn = fn.Fn();
}

}  // namespace

const char* RefusalName(Refusal r) {
    switch (r) {
    case Refusal::NotReady: return "catalogue not ready";
    case Refusal::Digest:   return "digest";
    case Refusal::Index:    return "index";
    case Refusal::Caller:   return "caller";
    case Refusal::NoBody:   return "nobody";
    case Refusal::Reach:    return "reach";
    case Refusal::Budget:   return "budget";
    default:                return "?";
    }
}

Counts GetCounts() { return g_counts; }

bool KeptInEar(const char* act) {
    static const std::string red = coop::config::ResolveEnum(coop::config_registry::rows::guest_act_sound_red);
    return red == act;
}

void SayPlaced(const char* act, int n) {
    if (n <= 0) return;
    g_counts.actsPlaced += static_cast<uint32_t>(n);
    UE_LOGI("sound_relay: another player's %s: %d sound(s) played at the device", act, n);
}

void Watch2D(void* actor) { g_watched2D.Set(actor); }

void Mute2DFrom(void* actor) {
    if (actor) g_muted.push_back({actor, R::SlotOf(actor)});
}

ScopedSuppress2D::ScopedSuppress2D() : m_before(g_suppress2DCancelled), m_keptBase(g_keptCount) { ++g_suppress2DDepth; }
ScopedSuppress2D::~ScopedSuppress2D() {
    if (--g_suppress2DDepth == 0) g_keptCount = 0;
}
int ScopedSuppress2D::Cancelled() const { return g_suppress2DCancelled - m_before; }

int ScopedSuppress2D::PlaceAt(void* actor) {
    int played = 0;
    for (int i = m_keptBase; i < g_keptCount; ++i)
        if (coop::prop_sound::PlaySoundAtActor(actor, g_kept[i].sound, g_kept[i].volume, g_kept[i].pitch)) ++played;
    g_keptCount = m_keptBase;
    return played;
}

void Install(N::Session* session) {
    g_session.store(session, std::memory_order_release);
    InstallHook();
    Install2DHook();
    static bool s_landed = false;
    if (!s_landed) {
        s_landed = true;
        if (!ue_wrap::script_gate::WatchName(kRowLandedOn, kLandedTag, nullptr, &OnLandedOnPost))
            UE_LOGE("sound_relay: the watch on a trampoline's landing did not register -- its spring is heard by its jumper alone");
    }
    const bool want = session && session->connected();
    if (g_fn && want != g_armed && H::SetArmed(g_fn, &OnPlaySoundAtPre, want)) g_armed = want;
    if (g_fn2D && want != g_armed2D && H::SetArmed(g_fn2D, &OnPlaySound2DPre, want)) g_armed2D = want;
}

void OnSoundAt(int senderSlot, const N::SoundAtPayload& p) {
    N::Session* const s = g_session.load(std::memory_order_acquire);
    if (!s || senderSlot < 0 || senderSlot >= N::kMaxPeers) return;
    // A client's one link is the host, whose sound is judged already; the host hears clients only, and judges each ask.
    const bool host = s->role() == N::Role::Host;
    if (host && senderSlot < 1) return;
    void* const local = coop::players::Registry::Get().Local();
    if (!local) return;
    const C::Entry* entry = nullptr;
    switch (C::Lookup(p.catalogue, p.sound, entry)) {
    case C::Resolve::Ok: break;
    case C::Resolve::NotReady: Refuse(senderSlot, Refusal::NotReady, p.sound); return;
    case C::Resolve::Digest:   Refuse(senderSlot, Refusal::Digest, p.sound); return;
    case C::Resolve::Index:    Refuse(senderSlot, Refusal::Index, p.sound); return;
    }
    if (host) {
        Refusal why{};
        if (!coop::sound_judge::Allow(*s, static_cast<uint8_t>(senderSlot), *entry, p, why)) {
            Refuse(senderSlot, why, p.sound);
            return;
        }
    }
    if (!std::isfinite(p.loc[0]) || !std::isfinite(p.loc[1]) || !std::isfinite(p.loc[2])) return;
    void* const sound = Asset(entry->path.c_str());
    if (!sound) return;
    N::SoundAtPayload out = p;
    C::Clamp(*entry, out.volume, out.pitch);
    // A small sound is played with the near falloff or not at all; the host sends it on either way.
    void* const nearFalloff = entry->nearOnly ? coop::prop_sound::NearFieldAttenuation() : nullptr;
    if (!entry->nearOnly || nearFalloff) {
        void* const att = nearFalloff ? nearFalloff : entry->attenuation ? Asset(entry->attenuation) : nullptr;
        ue_wrap::engine::PlaySoundAtLocation(local, sound, {out.loc[0], out.loc[1], out.loc[2]}, att, out.volume, out.pitch);
        ++g_counts.played;
        if (entry->callers & C::kSpark) ++g_counts.playedSparks;
        if (nearFalloff) ++g_counts.playedNear;
        g_counts.lastPlayed = p.sound;
        unsigned held = 0;
        if (SayNow(*entry, g_sparkPlayed, held))
            UE_LOGI("sound_relay: slot %d's index %u played '%ls' at (%.0f,%.0f,%.0f) (%u unsaid before it)", senderSlot,
                    static_cast<unsigned>(p.sound), entry->path.c_str(), p.loc[0], p.loc[1], p.loc[2], held);
    }
    // The host sends a client's judged sound to every other client, with the digest and the values it played.
    if (host) s->SendReliable(N::ReliableKind::SoundAt, &out, sizeof(out), senderSlot);
}

void OnDisconnect() {
    if (g_fn && g_armed && H::SetArmed(g_fn, &OnPlaySoundAtPre, false)) g_armed = false;
    if (g_fn2D && g_armed2D && H::SetArmed(g_fn2D, &OnPlaySound2DPre, false)) g_armed2D = false;
    for (NotListed& n : g_notListed) n = {};   // a new world may load other sounds at these addresses
    g_notListedNext = 0;
    g_muted.clear();
    g_session.store(nullptr, std::memory_order_release);
}

}  // namespace coop::sound_relay
