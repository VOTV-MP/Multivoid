// coop/props/prop_act_dingus.cpp -- the dingus's music and petting (families 51 and 52 of prop_act's registry); see
// coop/props/prop_act_dingus.h.
//
// 0.9.0n prop_dingus_C: actionOptionIndex runs `touch` first, whatever the action (the find, coop/props/dingus_sync), then action 5
// toggles `ws1`, the music, and action 6 plays `spk` at the pitch 1 + `b` and raises `b`, which its tick lowers; past 1 the class's
// own act follows, which stays the presser's. A found dingus is quieter once it was loaded (`ws1`'s volume 0.05, not 0.3), so the
// volume goes with the switch: a player hears the music as loud as the one who turned it on.

#include "coop/props/prop_act_dingus.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/element/element.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/props/prop_act_families.h"
#include "coop/props/prop_act_request.h"
#include "coop/props/prop_act_run.h"
#include "coop/props/prop_act_state.h"

#include "ue_wrap/actors/dingus.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/component_calls.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/facts/function_row.h"

#include <cmath>
#include <cstdint>
#include <cstring>
#include <optional>

namespace coop::prop_act_dingus {
namespace {

namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace D  = ue_wrap::dingus;
namespace CC = ue_wrap::component_calls;
namespace EL = coop::element;
namespace sg = ue_wrap::script_gate;
namespace RQ = coop::prop_act_request;
namespace PF = coop::prop_act_families;
using coop::prop_act_host::Tally;

UE_FACT_FN(kRowAction, "prop_act_dingus", L"prop_dingus_C", L"actionOptionIndex", Declared);
UE_FACT_FN(kRowTouch, "prop_act_dingus", L"prop_dingus_C", L"touch", Declared);
constexpr int kTagMusic = 0x50444701, kTagTouch = 0x50444702, kTagPet = 0x50444703;   // "PDG" 1..3

constexpr const wchar_t* kClasses[] = {L"prop_dingus_C", L"prop_dingus2_C", L"prop_dingus4ugly_C", L"prop_dingus5erie_C", nullptr};
constexpr uint8_t kActMusic = 5, kActPet = 6;   // the game's interaction actions
constexpr uint8_t kMusicKind = 26, kPetKind = 27;
constexpr uint8_t kMusicLen = 1 + sizeof(float);   // on or off, the volume
constexpr uint8_t kPetLen = 1 + sizeof(float);     // the presser's slot, the pitch
constexpr float kMaxVolume = 1.f;
constexpr float kMinPitch = 1.f, kMaxPitch = 2.1f;   // 1 + `b`, whose act past 1 ends the petting
constexpr const char* kMusicDead = "a client's switch of a dingus's music runs on its own copy only, and nobody else hears it";
constexpr const char* kTouchDead = "a dingus's music stopped by its find is told at its next switch";
constexpr const char* kPetDead = "a dingus is petted for its presser alone";

R::InstanceOffset s_ws1(L"ws1");
R::InstanceOffset s_spk(L"spk");
R::InstanceOffset s_volume(L"VolumeMultiplier");

void* ComponentOf(void* dingus, R::InstanceOffset& at) {
    const int32_t off = dingus ? at.Of(dingus) : -1;
    void* const comp = off >= 0 ? *reinterpret_cast<void* const*>(static_cast<const char*>(dingus) + off) : nullptr;
    return comp && R::IsLive(comp) ? comp : nullptr;
}

float VolumeOf(void* ws1) {
    const int32_t off = ws1 ? s_volume.Of(ws1) : -1;
    return off >= 0 ? *reinterpret_cast<const float*>(static_cast<const char*>(ws1) + off) : -1.f;
}

bool Within(float v, float lo, float hi) { return std::isfinite(v) && v >= lo && v <= hi; }

uint8_t ActionOf(const sg::Call& c) {
    static R::ParamOffset s_action(L"action");
    const int32_t off = c.function && c.locals ? s_action.Of(c.function) : -1;
    return off >= 0 ? c.locals[off] : 0xFF;
}

bool IsHost() {
    N::Session* const s = RQ::internal::LinkedSession();
    return s && s->role() == N::Role::Host;
}
bool IsClient() {
    N::Session* const s = RQ::internal::LinkedSession();
    return s && s->role() == N::Role::Client;
}

// Both verbs carry one float in verb[0..3] and nothing else.
void Encode(float v, char (&verb)[N::kPropActVerbBytes]) {
    std::memset(verb, 0, sizeof(verb));
    std::memcpy(verb, &v, sizeof(v));
}
bool Decode(const char (&verb)[N::kPropActVerbBytes], float lo, float hi, float& v) {
    std::memcpy(&v, verb, sizeof(v));
    for (size_t i = sizeof(v); i < sizeof(verb); ++i)
        if (verb[i] != 0) return false;
    return Within(v, lo, hi);
}

bool Ask(void* dingus, EL::ElementId eid, float v, N::PropActFamily family) {
    RQ::Pending p;
    p.eid = eid;
    p.row = RQ::kFamily;
    p.target.Set(dingus);
    Encode(v, p.verb);
    return RQ::Ask(p, family);
}

// ---- the music: a level ----

bool ReadMusic(void* dingus, uint8_t* buf, uint8_t& len) {
    const int on = D::ReadMusicOn(dingus);
    const float volume = VolumeOf(ComponentOf(dingus, s_ws1));
    if (on < 0 || !Within(volume, 0.f, kMaxVolume)) return false;
    buf[0] = static_cast<uint8_t>(on);
    std::memcpy(buf + 1, &volume, sizeof(volume));
    len = kMusicLen;
    return true;
}

bool ValidMusic(const uint8_t* buf, uint8_t len) {
    if (len != kMusicLen || buf[0] > 1) return false;
    float volume = 0.f;
    std::memcpy(&volume, buf + 1, sizeof(volume));
    return Within(volume, 0.f, kMaxVolume);
}

// CLIENT: the host's music onto this copy; one that plays already is not started over.
bool WriteMusic(void* dingus, const uint8_t* buf, uint8_t len, bool /*join: the same either way*/) {
    void* const ws1 = ComponentOf(dingus, s_ws1);
    const int now = D::ReadMusicOn(dingus);
    if (len != kMusicLen || !ws1 || now < 0) return false;
    float volume = 0.f;
    std::memcpy(&volume, buf + 1, sizeof(volume));
    if (!CC::SetVolumeMultiplier(ws1, volume)) return false;
    if (now == buf[0]) return true;
    return buf[0] ? CC::Activate(ws1, true) : CC::CallParamlessNamed(ws1, L"Deactivate");
}

// CLIENT: the switch is cancelled and asked. The find the cancelled body would have made is run here first, so its achievement is
// this player's and its report goes to the host ahead of the ask.
sg::Verdict PreMusic(const sg::Call& c) {
    if (!IsClient() || !c.object || ActionOf(c) != kActMusic || MusicOff()) return sg::Verdict::Run;
    EL::ElementId eid = EL::kInvalidId;
    if (!PF::SharedTarget(c.object, EL::ElementType::Prop, eid)) return sg::Verdict::Run;   // a copy the host does not own is the game's
    const float volume = VolumeOf(ComponentOf(c.object, s_ws1));
    if (!Within(volume, 0.f, kMaxVolume)) return sg::Verdict::Run;
    if (D::ReadFound(c.object) == 0) CC::CallParamlessNamed(c.object, L"touch");
    Ask(c.object, eid, volume, N::PropActFamily::DingusMusic);
    return sg::Verdict::Cancel;
}

// HOST: the switch ran on the host's copy, whoever pressed, or a find stopped the music: every client is told.
void PostMusic(const sg::Call& c) {
    if (IsHost() && c.object && ActionOf(c) == kActMusic) coop::prop_act_state::Changed(c.object);
}
void PostTouch(const sg::Call& c) {
    if (IsHost() && c.object && D::IsDingus(c.object)) coop::prop_act_state::Changed(c.object);
}

std::optional<Tally> JudgeMusic(N::Session&, uint8_t, const N::PropActRequestPayload& req, void*) {
    float volume = 0.f;
    if (!Decode(req.verb, 0.f, kMaxVolume, volume)) return Tally::FitFamilyArg;
    return std::nullopt;
}

// The game's own switch on the host's copy, as loud as the louder of the two copies; its end is watched (PostMusic).
bool ApplyMusic(N::Session&, uint8_t slot, const N::PropActRequestPayload& req, void* dingus) {
    void* const ws1 = ComponentOf(dingus, s_ws1);
    float volume = 0.f;
    if (!ws1 || !Decode(req.verb, 0.f, kMaxVolume, volume)) return false;
    if (volume > VolumeOf(ws1)) CC::SetVolumeMultiplier(ws1, volume);
    if (!coop::prop_act_run::RunAction(dingus, kActMusic, nullptr)) return false;
    UE_LOGI("prop_act_dingus: HOST slot %u switched a dingus's music %s", static_cast<unsigned>(slot),
            D::ReadMusicOn(dingus) == 1 ? "on" : "off");
    return true;
}

// ---- the petting: an event ----

struct Pet {
    uint8_t slot = 0;
    float pitch = kMinPitch;
};
Pet g_pet;   // HOST: the petting being told, read by ReadPet inside Changed

void Tell(void* dingus, uint8_t slot, float pitch) {
    g_pet = Pet{slot, pitch};
    coop::prop_act_state::Changed(dingus, kPetKind);
}

bool ReadPet(void*, uint8_t* buf, uint8_t& len) {
    buf[0] = g_pet.slot;
    std::memcpy(buf + 1, &g_pet.pitch, sizeof(g_pet.pitch));
    len = kPetLen;
    return true;
}

bool ValidPet(const uint8_t* buf, uint8_t len) {
    if (len != kPetLen || buf[0] >= N::kMaxPeers) return false;
    float pitch = 0.f;
    std::memcpy(&pitch, buf + 1, sizeof(pitch));
    return Within(pitch, kMinPitch, kMaxPitch);
}

bool Play(void* dingus, float pitch) {
    void* const spk = ComponentOf(dingus, s_spk);
    return spk && CC::SetPitchMultiplier(spk, pitch) && CC::Activate(spk, true);
}

// CLIENT: another player's petting sounds on this copy; the presser's own copy made it already.
bool WritePet(void* dingus, const uint8_t* buf, uint8_t len, bool /*join: an event is never a joiner's*/) {
    if (len != kPetLen) return false;
    if (buf[0] == coop::players::Registry::Get().LocalPeerId()) return true;
    float pitch = 0.f;
    std::memcpy(&pitch, buf + 1, sizeof(pitch));
    return Play(dingus, pitch);
}

// The petting ran on this machine's copy: the host tells it, a client asks the host to.
void PostPet(const sg::Call& c) {
    if (!c.object || ActionOf(c) != kActPet) return;
    float pitch = 0.f;
    if (!CC::ReadPitchMultiplier(ComponentOf(c.object, s_spk), pitch) || !Within(pitch, kMinPitch, kMaxPitch)) return;
    if (IsHost()) return Tell(c.object, 0, pitch);
    EL::ElementId eid = EL::kInvalidId;
    if (IsClient() && PF::SharedTarget(c.object, EL::ElementType::Prop, eid)) Ask(c.object, eid, pitch, N::PropActFamily::DingusPet);
}

std::optional<Tally> JudgePet(N::Session&, uint8_t, const N::PropActRequestPayload& req, void*) {
    float pitch = 0.f;
    if (!Decode(req.verb, kMinPitch, kMaxPitch, pitch)) return Tally::FitFamilyArg;
    return std::nullopt;
}

bool ApplyPet(N::Session&, uint8_t slot, const N::PropActRequestPayload& req, void* dingus) {
    float pitch = 0.f;
    if (!Decode(req.verb, kMinPitch, kMaxPitch, pitch) || !Play(dingus, pitch)) return false;
    Tell(dingus, slot, pitch);
    return true;
}

sg::Verdict PreRun(const sg::Call&) { return sg::Verdict::Run; }

// ---- the registry's entries ----

const PF::WatchDef kMusicWatches[] = {
    {kRowAction, kTagMusic, &PreMusic, "music", kMusicDead, &PostMusic},
    {kRowTouch, kTagTouch, &PreRun, "touch", kTouchDead, &PostTouch},
};
const PF::WatchDef kPetWatches[] = {{kRowAction, kTagPet, &PreRun, "pet", kPetDead, &PostPet}};

const PF::Family kMusicFamily = {
    .id = static_cast<uint8_t>(N::PropActFamily::DingusMusic),
    .name = "dingus music",
    .target = EL::ElementType::Prop,
    .apply = PF::Apply::HostRun,
    .watches = kMusicWatches,
    .watchCount = sizeof(kMusicWatches) / sizeof(kMusicWatches[0]),
    .judge = &JudgeMusic,
    .applyHostRun = &ApplyMusic,
    .ignoresReservation = true,
    .ignoresHold = true,   // the switch moves nothing
    .stateKind = kMusicKind,
    .stateClasses = kClasses,
    .read = &ReadMusic,
    .write = &WriteMusic,
    .valid = &ValidMusic,
};
const PF::Registrar kRegisterMusic(kMusicFamily);

const PF::Family kPetFamily = {
    .id = static_cast<uint8_t>(N::PropActFamily::DingusPet),
    .name = "dingus petting",
    .target = EL::ElementType::Prop,
    .apply = PF::Apply::HostRun,
    .watches = kPetWatches,
    .watchCount = sizeof(kPetWatches) / sizeof(kPetWatches[0]),
    .judge = &JudgePet,
    .serveBudget = {8.0f, 8.0f},   // a press each time the last sound ends, or faster
    .queueDepth = 8,
    .applyHostRun = &ApplyPet,
    .ignoresReservation = true,
    .ignoresHold = true,
    .stateKind = kPetKind,
    .stateClasses = kClasses,
    .read = &ReadPet,
    .write = &WritePet,
    .valid = &ValidPet,
    .event = true,
};
const PF::Registrar kRegisterPet(kPetFamily);

}  // namespace

bool MusicOff() {
    static const bool off = coop::config::ResolveEnum(coop::config_registry::rows::dingus_red) == "music";
    return off;
}

}  // namespace coop::prop_act_dingus
