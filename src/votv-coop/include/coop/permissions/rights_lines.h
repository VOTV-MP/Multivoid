// coop/permissions/rights_lines.h -- the rights the host gives a friend by name: one table, in the order a screen
// shows them, read by `/mv user <who> rights` and by whatever draws a right. A row carries all that is said of it,
// so a new right is one row. Engine-free.
//
// Two wordings. The host's own page draws `label`, the name of the control. Whatever a guest reads of a right --
// the line that tells him of a change, his own row, the note beside the buttons, a refusal -- draws `phrase`, which
// reads after "you may". The words are marked for the templates and translated where they are drawn.

#pragma once

#include "coop/permissions/explicit_only.h"
#include "coop/permissions/gameplay_nodes.h"
#include "coop/permissions/grants_core.h"
#include "l10n/mark.h"

#include <cstdint>
#include <string>
#include <string_view>

namespace coop::permissions::rights {

// Which part of the screen a line stands in.
enum class Part : uint8_t { Moderation, Together, Rules, World, Cheats };

// The answer to anybody but the host whose edit would give a right of coop/permissions/explicit_only.
inline constexpr std::string_view kOnlyHostGives = L10N_MARK("Only the host gives this right.");

// What a player the host said nothing about holds of it: No, Yes, or whatever the game's Settings say (the cheats,
// whose declared default is therefore never compared with).
enum class Usual : uint8_t { No, Yes, Settings };

struct Line {
    const char* token;  // the word the command takes
    const char* node;
    Part        part;
    Usual       usual;
    bool        inRun;      // `run` gives it
    grants::Projected bit;  // the bit its holder is sent (coop/permissions/grants_core.h)
    const char* label;      // the host's page's name of it
    const char* phrase;     // what a guest is told of it; null for the cheats' own line (Part::Cheats), told elsewhere
    const char* hover;      // what the host's page's "(?)" says of it, or null
    const char* offHover;   // said there too while the player does not hold it, or null
};

inline constexpr Line kLines[] = {
    {"kick", "multivoid.kick", Part::Moderation, Usual::No, true, grants::Projected::Kick, L10N_MARK("Kick players"),
     L10N_MARK("kick players"), L10N_MARK("They can come back."), nullptr},
    {"ban", "multivoid.ban", Part::Moderation, Usual::No, true, grants::Projected::Ban, L10N_MARK("Ban players"),
     L10N_MARK("ban players"), L10N_MARK("Only you can lift a ban."), nullptr},
    {"mute", "multivoid.mute", Part::Moderation, Usual::No, true, grants::Projected::Mute, L10N_MARK("Mute players"),
     L10N_MARK("mute players"), L10N_MARK("Nobody hears a muted player. They cannot lift your own mutes."), nullptr},
    {"cremate", "multivoid.cremate", Part::Moderation, Usual::No, true, grants::Projected::Cremate,
     L10N_MARK("Send to crematorium"), L10N_MARK("send players to the crematorium"),
     L10N_MARK("The player sent there is out of the game when it burns. They can come back."), nullptr},
    {"bring", "multivoid.tphere", Part::Together, Usual::No, true, grants::Projected::Tphere,
     L10N_MARK("Bring players to them"), L10N_MARK("bring players to you"),
     L10N_MARK("For a friend who is stuck. Everyone is told."), nullptr},
    {"rules", "multivoid.set", Part::Rules, Usual::No, true, grants::Projected::Rules,
     L10N_MARK("Change the co-op rules"), L10N_MARK("change the co-op rules"),
     L10N_MARK("Voice range, the radio and which messages everybody sees are among them. Only for this game: your own "
               "settings stay."),
     nullptr},
    // Not part of `run`: who holds it can turn the cheats on for everyone.
    {"cheats-switch", kCheatsSwitchNode, Part::Rules, Usual::No, false, grants::Projected::CheatsSwitch,
     L10N_MARK("Turn cheats on and off"), L10N_MARK("turn cheats on and off"),
     L10N_MARK("They can then turn cheats on for everyone, themselves included, and choose who may use them."), nullptr},
    // Not part of `run`: a cheat that hurts, given by name.
    {"lightning", "multivoid.lightning", Part::Moderation, Usual::No, false, grants::Projected::Lightning,
     L10N_MARK("Strike with lightning"), L10N_MARK("strike players with lightning"),
     L10N_MARK("Works only while cheats are on. The blast hurts whoever stands near."), nullptr},
    {"print", gameplay_nodes::kPrinterUse.node, Part::World, Usual::Yes, false, grants::Projected::Print,
     L10N_MARK("Use the 3D printer"), L10N_MARK("use the 3D printer"), nullptr, nullptr},
    {"tool-remove", gameplay_nodes::kToolgunRemove.node, Part::World, Usual::Yes, false, grants::Projected::ToolRemove,
     L10N_MARK("Remove with tool gun"), L10N_MARK("remove things with the tool gun"), nullptr,
     L10N_MARK("Against a griefer use Ban.")},
    {"tool-change", gameplay_nodes::kToolgunPropProps.node, Part::World, Usual::Yes, false,
     grants::Projected::ToolChange, L10N_MARK("Change with tool gun"), L10N_MARK("change things with the tool gun"),
     L10N_MARK("Freeze, make static, put to sleep."), L10N_MARK("Against a griefer use Ban.")},
    {"cheats", "multivoid.dev.local.cheats", Part::Cheats, Usual::Settings, false, grants::Projected::Cheats,
     L10N_MARK("Sandbox menu and cheats"), nullptr, nullptr, nullptr},
};

// The line's bit in the word of bits a client is sent.
constexpr uint32_t BitOf(const Line& line) { return 1u << static_cast<uint32_t>(line.bit); }

// The bits of the lines a guest is told of (every line with a phrase), and those of them a player the host said
// nothing about holds.
uint32_t ToldBits();
uint32_t UsualBits();

// The told lines' bits that were given and taken between two words of bits; other bits are not looked at.
struct Change {
    uint32_t given = 0;
    uint32_t taken = 0;
};
Change ChangeOf(uint32_t before, uint32_t after);

// The line a word names, or null. The word is lower-case.
const Line* Find(std::string_view token);

// The told line (one with a phrase) whose node is `node`, or null.
const Line* OfNode(std::string_view node);

// The words of the table, "kick, ban, ...", for a refusal that lists them.
std::string Tokens();

}  // namespace coop::permissions::rights
