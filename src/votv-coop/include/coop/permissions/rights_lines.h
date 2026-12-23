// coop/permissions/rights_lines.h -- the rights the host gives a friend by name: one table, in the order a screen
// shows them, read by `/mv user <who> rights`. Engine-free.

#pragma once

#include "coop/permissions/gameplay_nodes.h"

#include <cstdint>
#include <string>
#include <string_view>

namespace coop::permissions::rights {

// Which part of the screen a line stands in.
enum class Part : uint8_t { Moderation, Together, World, Cheats };

// What a player the host said nothing about holds of it: No, Yes, or whatever the game's Settings say (the cheats,
// whose declared default is therefore never compared with).
enum class Usual : uint8_t { No, Yes, Settings };

struct Line {
    const char* token;  // the word the command takes
    const char* node;
    Part        part;
    Usual       usual;
    bool        inRun;  // `run` gives it
};

inline constexpr Line kLines[] = {
    {"kick", "multivoid.kick", Part::Moderation, Usual::No, true},
    {"ban", "multivoid.ban", Part::Moderation, Usual::No, true},
    {"mute", "multivoid.mute", Part::Moderation, Usual::No, true},
    {"cremate", "multivoid.cremate", Part::Moderation, Usual::No, true},
    {"bring", "multivoid.tphere", Part::Together, Usual::No, true},
    {"print", gameplay_nodes::kPrinterUse.node, Part::World, Usual::Yes, false},
    {"tool-remove", gameplay_nodes::kToolgunRemove.node, Part::World, Usual::Yes, false},
    {"tool-change", gameplay_nodes::kToolgunPropProps.node, Part::World, Usual::Yes, false},
    {"cheats", "multivoid.dev.local.cheats", Part::Cheats, Usual::Settings, false},
};

// The line a word names, or null. The word is lower-case.
const Line* Find(std::string_view token);

// The words of the table, "kick, ban, ...", for a refusal that lists them.
std::string Tokens();

}  // namespace coop::permissions::rights
