// coop/creatures/creature_show_wire.cpp -- see coop/creatures/creature_show_wire.h.

#include "coop/creatures/creature_show_wire.h"

#include "coop/element/registry.h"  // IsAllowedHostAllocatedEid

#include "ue_wrap/core/log.h"

#include <cmath>
#include <cstring>
#include <limits>

namespace coop::creature_show_wire {
namespace {

namespace N = coop::net;

enum class Need : uint8_t { Unused, Required, Optional };

// What each op names, in the ops' order.
struct Spec {
    Need    asset, atten, component, section;
    bool    place, turn, scale, volume, pitch, position, value;
    uint8_t flags;
};
constexpr Need U = Need::Unused, R = Need::Required, O = Need::Optional;
constexpr Spec kSpecs[N::kCreatureShowOps] = {
    // asset atten component section | place turn scale volume pitch position value | flags
    {R, O, U, U, true, false, false, true, true, false, false, 0},    // SoundAt
    {R, U, U, U, true, true, true, false, false, false, false, 0},    // EffectAt
    {R, U, R, O, false, false, false, false, true, true, false, N::kCreatureShowLooping},  // Montage
    {O, U, R, U, false, false, false, true, true, false, false,
     N::kCreatureShowRestart | N::kCreatureShowLooping},              // AudioPlay
    {U, U, R, U, false, false, false, false, false, false, false, 0},  // AudioStop
    {U, U, R, U, true, false, false, false, false, false, false, N::kCreatureShowRestart},  // Burst
    {U, U, U, R, false, false, false, false, false, false, true, 0},   // Look
    {R, U, R, U, true, true, true, false, false, false, false, 0},     // EffectOn
    {R, U, U, U, false, false, false, true, true, false, false, 0},    // SoundFlat
    {U, U, R, U, false, false, false, false, false, false, false, 0},  // ParticleStop
};

constexpr const char* kName[static_cast<int>(Reject::Count)] = {
    "none",     "length",     "op",         "eid",     "flags",  "padding",   "asset", "attenuation",
    "component", "section",   "a field its op does not name", "not finite", "volume", "pitch",  "scale", "position"};

uint32_t g_refused[static_cast<int>(Reject::Count)] = {};

bool Fits(Need need, bool none) { return need == Need::Optional || (need == Need::Required) != none; }

bool Zero(const float (&v)[3]) { return v[0] == 0.f && v[1] == 0.f && v[2] == 0.f; }

bool Finite(const float (&v)[3]) { return std::isfinite(v[0]) && std::isfinite(v[1]) && std::isfinite(v[2]); }

bool Within(float v, float low, float high) { return v >= low && v <= high; }

N::CreatureShowPayload Base(uint32_t eid, uint8_t op, uint16_t tag) {
    N::CreatureShowPayload p{};
    p.eid = eid;
    p.op = op;
    p.tag = tag;
    p.component = N::kCreatureShowNoComponent;
    p.asset = N::kCreatureShowNone;
    p.atten = N::kCreatureShowNone;
    p.section = N::kCreatureShowNone;
    return p;
}

// The length, then the fields, with nothing counted.
Reject Read(const void* bytes, size_t len, N::CreatureShowPayload& out) {
    if (!bytes || len != sizeof(out)) return Reject::Length;
    std::memcpy(&out, bytes, sizeof(out));
    return Check(out);
}

}  // namespace

N::CreatureShowPayload SoundAt(uint32_t eid, uint16_t tag, uint16_t asset, uint16_t atten, const float (&place)[3],
                               float volume, float pitch) {
    N::CreatureShowPayload p = Base(eid, N::kCreatureShowSoundAt, tag);
    p.asset = asset;
    p.atten = atten;
    std::memcpy(p.place, place, sizeof(p.place));
    p.volume = volume;
    p.pitch = pitch;
    return p;
}

N::CreatureShowPayload EffectAt(uint32_t eid, uint16_t tag, uint16_t asset, const float (&place)[3],
                                const float (&turn)[3], const float (&scale)[3]) {
    N::CreatureShowPayload p = Base(eid, N::kCreatureShowEffectAt, tag);
    p.asset = asset;
    std::memcpy(p.place, place, sizeof(p.place));
    std::memcpy(p.turn, turn, sizeof(p.turn));
    std::memcpy(p.scale, scale, sizeof(p.scale));
    return p;
}

N::CreatureShowPayload Montage(uint32_t eid, uint16_t tag, uint16_t asset, uint8_t component, uint16_t section,
                               float rate, float position, bool looping) {
    N::CreatureShowPayload p = Base(eid, N::kCreatureShowMontage, tag);
    p.asset = asset;
    p.component = component;
    p.section = section;
    p.pitch = rate;
    p.position = position;
    p.flags = looping ? N::kCreatureShowLooping : 0;
    return p;
}

N::CreatureShowPayload AudioPlay(uint32_t eid, uint16_t tag, uint16_t asset, uint8_t component, float volume,
                                 float pitch, bool restart, bool looping) {
    N::CreatureShowPayload p = Base(eid, N::kCreatureShowAudioPlay, tag);
    p.asset = asset;
    p.component = component;
    p.volume = volume;
    p.pitch = pitch;
    p.flags = static_cast<uint8_t>((restart ? N::kCreatureShowRestart : 0) | (looping ? N::kCreatureShowLooping : 0));
    return p;
}

N::CreatureShowPayload AudioStop(uint32_t eid, uint16_t tag, uint8_t component) {
    N::CreatureShowPayload p = Base(eid, N::kCreatureShowAudioStop, tag);
    p.component = component;
    return p;
}

N::CreatureShowPayload Burst(uint32_t eid, uint16_t tag, uint8_t component, const float (&relative)[3],
                             bool restart) {
    N::CreatureShowPayload p = Base(eid, N::kCreatureShowBurst, tag);
    p.component = component;
    std::memcpy(p.place, relative, sizeof(p.place));
    p.flags = restart ? N::kCreatureShowRestart : 0;
    return p;
}

N::CreatureShowPayload Look(uint32_t eid, uint16_t tag, uint16_t place, int32_t value) {
    N::CreatureShowPayload p = Base(eid, N::kCreatureShowLook, tag);
    p.section = place;
    p.value = value;
    return p;
}

N::CreatureShowPayload EffectOn(uint32_t eid, uint16_t tag, uint16_t asset, uint8_t component, const float (&relative)[3],
                                const float (&turn)[3], const float (&scale)[3]) {
    N::CreatureShowPayload p = Base(eid, N::kCreatureShowEffectOn, tag);
    p.asset = asset;
    p.component = component;
    std::memcpy(p.place, relative, sizeof(p.place));
    std::memcpy(p.turn, turn, sizeof(p.turn));
    std::memcpy(p.scale, scale, sizeof(p.scale));
    return p;
}

N::CreatureShowPayload SoundFlat(uint32_t eid, uint16_t tag, uint16_t asset, float volume, float pitch) {
    N::CreatureShowPayload p = Base(eid, N::kCreatureShowSoundFlat, tag);
    p.asset = asset;
    p.volume = volume;
    p.pitch = pitch;
    return p;
}

N::CreatureShowPayload ParticleStop(uint32_t eid, uint16_t tag, uint8_t component) {
    N::CreatureShowPayload p = Base(eid, N::kCreatureShowParticleStop, tag);
    p.component = component;
    return p;
}

Reject Check(const N::CreatureShowPayload& p) {
    if (p.op >= N::kCreatureShowOps) return Reject::Op;
    const Spec& spec = kSpecs[p.op];
    if (!coop::element::Registry::IsAllowedHostAllocatedEid(p.eid)) return Reject::Eid;
    if (p.flags & ~spec.flags) return Reject::Flags;
    if (p.pad != 0 || p.pad2 != 0) return Reject::Padding;
    if (!Fits(spec.asset, p.asset == N::kCreatureShowNone)) return Reject::Asset;
    if (!Fits(spec.atten, p.atten == N::kCreatureShowNone)) return Reject::Atten;
    if (!Fits(spec.component, p.component == N::kCreatureShowNoComponent)) return Reject::Component;
    if (!Fits(spec.section, p.section == N::kCreatureShowNone)) return Reject::Section;
    if (p.op == N::kCreatureShowLook && p.section >= N::kCreatureShowLooks) return Reject::Section;
    // The packed struct's floats are copied out before a reference is taken of them.
    float place[3], turn[3], scale[3];
    std::memcpy(place, p.place, sizeof(place));
    std::memcpy(turn, p.turn, sizeof(turn));
    std::memcpy(scale, p.scale, sizeof(scale));
    const float volume = p.volume, pitch = p.pitch, position = p.position;
    if (!Finite(place) || !Finite(turn) || !Finite(scale) || !std::isfinite(volume) || !std::isfinite(pitch) ||
        !std::isfinite(position))
        return Reject::NotFinite;
    if ((!spec.place && !Zero(place)) || (!spec.turn && !Zero(turn)) || (!spec.scale && !Zero(scale)) ||
        (!spec.volume && volume != 0.f) || (!spec.pitch && pitch != 0.f) || (!spec.position && position != 0.f) ||
        (!spec.value && p.value != 0))
        return Reject::Unnamed;
    if (!Within(volume, 0.f, 16.f)) return Reject::Volume;
    if (!Within(pitch, 0.f, 4.f)) return Reject::Pitch;
    for (const float s : scale)
        if (!Within(s, 0.f, 20.f)) return Reject::Scale;
    if (!Within(position, 0.f, 600.f)) return Reject::Position;
    return Reject::None;
}

bool Take(const void* bytes, size_t len, N::CreatureShowPayload& out) {
    const Reject why = Read(bytes, len, out);
    if (why == Reject::None) return true;
    const uint32_t n = ++g_refused[static_cast<int>(why)];
    if (n == 1 || n == 2 || n == 4 || n == 8)
        UE_LOGW("creature_show_wire: a CreatureShow of %zu bytes refused (%s), %u so far", len,
                kName[static_cast<int>(why)], n);
    return false;
}

bool SpawnHiddenByteOk(uint8_t byte) { return byte <= 1; }

bool RunSelftest() {
    int checks = 0, failed = 0;
    const auto want = [&](const char* what, Reject got, Reject expected) {
        ++checks;
        if (got == expected) return;
        ++failed;
        UE_LOGE("creature_show_wire selftest FAIL: %s read as '%s', not '%s'", what, kName[static_cast<int>(got)],
                kName[static_cast<int>(expected)]);
    };

    constexpr uint32_t kEid = 7;
    constexpr uint16_t kTag = 0xBEEF;
    const float place[3] = {100.f, -200.f, 30.f};
    const float turn[3] = {0.f, 90.f, 0.f};
    const float scale[3] = {1.f, 1.f, 2.f};
    const N::CreatureShowPayload sound = SoundAt(kEid, kTag, 3, N::kCreatureShowNone, place, 10.f, 1.f);
    const N::CreatureShowPayload effect = EffectAt(kEid, kTag, 2, place, turn, scale);
    const N::CreatureShowPayload montage = Montage(kEid, kTag, 4, 1, 2, 1.5f, 0.25f, false);
    const N::CreatureShowPayload play = AudioPlay(kEid, kTag, N::kCreatureShowNone, 0, 1.f, 0.5f, true, true);
    const N::CreatureShowPayload stop = AudioStop(kEid, kTag, 0);
    const N::CreatureShowPayload burst = Burst(kEid, kTag, 5, place, true);
    const N::CreatureShowPayload look = Look(kEid, kTag, 3, -1);

    want("a sound at a place, volume 10", Check(sound), Reject::None);
    want("a sound with an attenuation", Check(SoundAt(kEid, kTag, 3, 1, place, 1.f, 1.f)), Reject::None);
    want("an effect at a place", Check(effect), Reject::None);
    want("a montage", Check(montage), Reject::None);
    want("a montage with no section", Check(Montage(kEid, kTag, 4, 1, N::kCreatureShowNone, 1.f, 0.f, false)),
         Reject::None);
    want("a looping montage", Check(Montage(kEid, kTag, 4, 1, 2, 1.f, 0.f, true)), Reject::None);
    want("an audio component's play", Check(play), Reject::None);
    want("a play that names an asset", Check(AudioPlay(kEid, kTag, 3, 0, 1.f, 1.f, false, false)), Reject::None);
    want("an audio component's stop", Check(stop), Reject::None);
    want("a burst", Check(burst), Reject::None);
    want("a look", Check(look), Reject::None);
    want("a look at the last place", Check(Look(kEid, kTag, N::kCreatureShowLooks - 1, 1)), Reject::None);
    want("a look holding the last asset place", Check(Look(kEid, kTag, 0, 32767)), Reject::None);
    const N::CreatureShowPayload on = EffectOn(kEid, kTag, 2, 3, place, turn, scale);
    const N::CreatureShowPayload flat = SoundFlat(kEid, kTag, 3, 1.f, 1.f);
    const N::CreatureShowPayload particleStop = ParticleStop(kEid, kTag, 5);
    want("an effect on a component", Check(on), Reject::None);
    want("a sound with no place", Check(flat), Reject::None);
    want("a particle's stop", Check(particleStop), Reject::None);

    const auto holds = [&](const char* what, bool held) {
        ++checks;
        if (held) return;
        ++failed;
        UE_LOGE("creature_show_wire selftest FAIL: %s", what);
    };
    holds("a spawn's hidden byte of 0 and of 1 passes", SpawnHiddenByteOk(0) && SpawnHiddenByteOk(1));
    holds("a spawn's hidden byte past 1 is refused", !SpawnHiddenByteOk(2) && !SpawnHiddenByteOk(255));

    // Each bad message is a good one with one field spoilt.
    const auto spoilt = [](N::CreatureShowPayload p, auto&& spoil) {
        spoil(p);
        return p;
    };
    const auto bad = [&](const char* what, const N::CreatureShowPayload& from, auto&& spoil, Reject expected) {
        want(what, Check(spoilt(from, spoil)), expected);
    };
    using P = N::CreatureShowPayload;
    constexpr float kNaN = std::numeric_limits<float>::quiet_NaN();
    constexpr float kInf = std::numeric_limits<float>::infinity();
    bad("an unknown op", sound, [](P& p) { p.op = N::kCreatureShowOps; }, Reject::Op);
    bad("eid 0", sound, [](P& p) { p.eid = 0; }, Reject::Eid);
    bad("no eid", sound, [](P& p) { p.eid = coop::element::kInvalidId; }, Reject::Eid);
    bad("a flag on a sound", sound, [](P& p) { p.flags = N::kCreatureShowRestart; }, Reject::Flags);
    bad("an unknown flag on a play", play, [](P& p) { p.flags = 0x04; }, Reject::Flags);
    bad("a looping burst", burst, [](P& p) { p.flags = N::kCreatureShowLooping; }, Reject::Flags);
    bad("a set pad", sound, [](P& p) { p.pad = 1; }, Reject::Padding);
    bad("a set second pad", sound, [](P& p) { p.pad2 = 1; }, Reject::Padding);
    bad("a sound of no asset", sound, [](P& p) { p.asset = N::kCreatureShowNone; }, Reject::Asset);
    bad("a stop naming an asset", stop, [](P& p) { p.asset = 3; }, Reject::Asset);
    bad("an effect with an attenuation", effect, [](P& p) { p.atten = 0; }, Reject::Atten);
    bad("a montage of no component", montage, [](P& p) { p.component = N::kCreatureShowNoComponent; },
        Reject::Component);
    bad("a sound naming a component", sound, [](P& p) { p.component = 0; }, Reject::Component);
    bad("a sound naming a section", sound, [](P& p) { p.section = 0; }, Reject::Section);
    bad("a look past the last place", look, [](P& p) { p.section = N::kCreatureShowLooks; }, Reject::Section);
    bad("a look of no place", look, [](P& p) { p.section = N::kCreatureShowNone; }, Reject::Section);
    bad("a peer's eid", sound, [](P& p) { p.eid = coop::element::kHostRangeSize; }, Reject::Eid);
    bad("an effect naming a component", effect, [](P& p) { p.component = 0; }, Reject::Component);
    bad("a montage with an attenuation", montage, [](P& p) { p.atten = 0; }, Reject::Atten);
    bad("a play naming an attenuation", play, [](P& p) { p.atten = 0; }, Reject::Atten);
    bad("a play naming a section", play, [](P& p) { p.section = 0; }, Reject::Section);
    bad("a stop with a flag", stop, [](P& p) { p.flags = N::kCreatureShowRestart; }, Reject::Flags);
    bad("a burst naming an asset", burst, [](P& p) { p.asset = 3; }, Reject::Asset);
    bad("a look naming an asset", look, [](P& p) { p.asset = 3; }, Reject::Asset);
    bad("a look naming an attenuation", look, [](P& p) { p.atten = 0; }, Reject::Atten);
    bad("a look naming a component", look, [](P& p) { p.component = 0; }, Reject::Component);
    bad("a montage with a place", montage, [](P& p) { p.place[0] = 1.f; }, Reject::Unnamed);
    bad("a sound with a turn", sound, [](P& p) { p.turn[1] = 1.f; }, Reject::Unnamed);
    bad("a sound with a scale", sound, [](P& p) { p.scale[2] = 1.f; }, Reject::Unnamed);
    bad("a stop with a volume", stop, [](P& p) { p.volume = 1.f; }, Reject::Unnamed);
    bad("a stop with a pitch", stop, [](P& p) { p.pitch = 1.f; }, Reject::Unnamed);
    bad("a sound with a position", sound, [](P& p) { p.position = 1.f; }, Reject::Unnamed);
    bad("a sound with a value", sound, [](P& p) { p.value = 1; }, Reject::Unnamed);
    bad("a place that is no number", sound, [](P& p) { p.place[2] = kNaN; }, Reject::NotFinite);
    bad("an endless turn", effect, [](P& p) { p.turn[0] = kInf; }, Reject::NotFinite);
    bad("a scale that is no number", effect, [](P& p) { p.scale[0] = kNaN; }, Reject::NotFinite);
    bad("an endless volume", sound, [](P& p) { p.volume = kInf; }, Reject::NotFinite);
    bad("a pitch that is no number", sound, [](P& p) { p.pitch = kNaN; }, Reject::NotFinite);
    bad("a position that is no number", montage, [](P& p) { p.position = kNaN; }, Reject::NotFinite);
    bad("volume 17", sound, [](P& p) { p.volume = 17.f; }, Reject::Volume);
    bad("a volume under zero", sound, [](P& p) { p.volume = -1.f; }, Reject::Volume);
    bad("pitch 4.5", sound, [](P& p) { p.pitch = 4.5f; }, Reject::Pitch);
    bad("a rate under zero", montage, [](P& p) { p.pitch = -0.5f; }, Reject::Pitch);
    bad("scale 21", effect, [](P& p) { p.scale[1] = 21.f; }, Reject::Scale);
    bad("a scale under zero", effect, [](P& p) { p.scale[2] = -1.f; }, Reject::Scale);
    bad("position 601", montage, [](P& p) { p.position = 601.f; }, Reject::Position);
    bad("a position under zero", montage, [](P& p) { p.position = -1.f; }, Reject::Position);
    bad("an attached effect of no component", on, [](P& p) { p.component = N::kCreatureShowNoComponent; },
        Reject::Component);
    bad("an attached effect of no asset", on, [](P& p) { p.asset = N::kCreatureShowNone; }, Reject::Asset);
    bad("an attached effect with a volume", on, [](P& p) { p.volume = 1.f; }, Reject::Unnamed);
    bad("a sound with no place naming one", flat, [](P& p) { p.place[0] = 1.f; }, Reject::Unnamed);
    bad("a sound with no place naming a component", flat, [](P& p) { p.component = 0; }, Reject::Component);
    bad("a sound with no place of volume 17", flat, [](P& p) { p.volume = 17.f; }, Reject::Volume);
    bad("a particle's stop of no component", particleStop, [](P& p) { p.component = N::kCreatureShowNoComponent; },
        Reject::Component);
    bad("a particle's stop naming an asset", particleStop, [](P& p) { p.asset = 3; }, Reject::Asset);

    N::CreatureShowPayload out{};
    uint8_t bytes[sizeof(sound) + 1] = {};
    std::memcpy(bytes, &sound, sizeof(sound));
    want("the exact length", Read(bytes, sizeof(sound), out), Reject::None);
    want("one byte short", Read(bytes, sizeof(sound) - 1, out), Reject::Length);
    want("one byte long", Read(bytes, sizeof(sound) + 1, out), Reject::Length);

    if (failed == 0) UE_LOGI("creature_show_wire selftest: ALL PASS (%d checks)", checks);
    return failed == 0;
}

}  // namespace coop::creature_show_wire
