#pragma once

#include <cstdint>

namespace coop::net { class Session; }

namespace coop::dev::rpg_hardening_drill {

enum class Fault : uint8_t {
    Off, RegistryCapacity, CopyCapacity, ReplayOrder, Recovery, CopyFlags, AimDirty, AimFlags, Rotation, Malformed,
    Envelope, Occupant,
};

enum class Verdict : uint8_t { Pass, Fail, Invalid };

bool Red(Fault fault);
bool FailSpawn(uint16_t seq);
void Tick(net::Session& session);

}

namespace coop::net {
dev::rpg_hardening_drill::Verdict CheckRpgPacketForDrill(bool red);
}
