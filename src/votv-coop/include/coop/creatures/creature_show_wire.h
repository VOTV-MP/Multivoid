// coop/creatures/creature_show_wire.h -- the bytes of CreatureShow: the message of each op, as the host makes it, and
// the check a received one passes before anything it names is looked up. An op names its fields; every other field is
// zero, or "none" for an index. Coop layer; pure.

#pragma once

#include "coop/net/protocol.h"

#include <cstddef>
#include <cstdint>

namespace coop::creature_show_wire {

// Why a message is one an honest host never sends.
enum class Reject : uint8_t {
    None, Length, Op, Eid, Flags, Padding, Asset, Atten, Component, Section, Unnamed, NotFinite, Volume, Pitch, Scale,
    Position, Count
};

// The message of each op. `tag` is the creature's class lists' own; the indexes are places in those lists; `atten` and
// `section` take kCreatureShowNone, a sound of an audio component's own takes it for `asset`.
coop::net::CreatureShowPayload SoundAt(uint32_t eid, uint16_t tag, uint16_t asset, uint16_t atten,
                                       const float (&place)[3], float volume, float pitch);
coop::net::CreatureShowPayload EffectAt(uint32_t eid, uint16_t tag, uint16_t asset, const float (&place)[3],
                                        const float (&turn)[3], const float (&scale)[3]);
coop::net::CreatureShowPayload Montage(uint32_t eid, uint16_t tag, uint16_t asset, uint8_t component, uint16_t section,
                                       float rate, float position, bool looping);
coop::net::CreatureShowPayload AudioPlay(uint32_t eid, uint16_t tag, uint16_t asset, uint8_t component, float volume,
                                         float pitch, bool restart, bool looping);
coop::net::CreatureShowPayload AudioStop(uint32_t eid, uint16_t tag, uint8_t component);
coop::net::CreatureShowPayload Burst(uint32_t eid, uint16_t tag, uint8_t component, const float (&relative)[3],
                                     bool restart);
coop::net::CreatureShowPayload Look(uint32_t eid, uint16_t tag, uint16_t place, int32_t value);
coop::net::CreatureShowPayload EffectOn(uint32_t eid, uint16_t tag, uint16_t asset, uint8_t component,
                                        const float (&relative)[3], const float (&turn)[3], const float (&scale)[3]);
coop::net::CreatureShowPayload SoundFlat(uint32_t eid, uint16_t tag, uint16_t asset, float volume, float pitch);
coop::net::CreatureShowPayload ParticleStop(uint32_t eid, uint16_t tag, uint8_t component);

// The first reason an honest host never produces, else None. The ranges: volume 0 to 16, pitch 0 to 4, each scale 0 to
// 20, position 0 to 600.
Reject Check(const coop::net::CreatureShowPayload& p);

// The receive edge: the exact length, then Check. False for a refused message, counted by its reason and said at the
// reason's first, second, fourth and eighth.
bool Take(const void* bytes, size_t len, coop::net::CreatureShowPayload& out);

// The "hidden on the host" byte of an EntitySpawn: an honest host sends 0 or 1.
bool SpawnHiddenByteOk(uint8_t byte);

// A boot check: one good message of every op is taken, one bad value of every field Check judges is refused for its
// own reason, and the spawn's byte is judged.
// Logs "creature_show_wire selftest: ALL PASS (<n> checks)" or one FAIL line per check.
bool RunSelftest();

}  // namespace coop::creature_show_wire
