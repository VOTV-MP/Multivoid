// coop/permissions/permissions_cases_grants.cpp -- the checks of coop/permissions/grants_core.h: the
// bit's read rule across serials and roles, the recompute rule at its edges, the expiry merge, the
// table's defaults, and the whole table of the two cheats rights.

#include "coop/cheats/cheat_rights.h"
#include "coop/permissions/grants_core.h"
#include "coop/permissions/permissions_selftest.h"

#include <cstddef>
#include <cstdint>
#include <string_view>

namespace coop::permissions {
namespace {

// The two cheats rights for every answer of the host's, row and world.
void RunCheatRightsCases(CheckSink& sink) {
    namespace G = grants;
    using Row = G::CheatRow;
    using Own = G::OwnAnswer;
    struct Unset {
        Row row;
        bool sandbox, menu, cheats;
    };
    constexpr Unset kUnset[] = {
        {Row::ByMode, true, true, false}, {Row::ByMode, false, false, false},
        {Row::Yes, true, true, true},     {Row::Yes, false, true, true},
        {Row::No, true, false, false},    {Row::No, false, false, false},
    };
    bool unset = true, allowed = true, denied = true, owner = true, oneOutside = true, off = true;
    for (const Unset& c : kUnset) {
        const G::CheatRights u = G::DecideCheatRights(true, false, Own::Unset, c.row, c.sandbox);
        const G::CheatRights a = G::DecideCheatRights(true, false, Own::Allowed, c.row, c.sandbox);
        const G::CheatRights d = G::DecideCheatRights(true, false, Own::Denied, c.row, c.sandbox);
        const G::CheatRights o = G::DecideCheatRights(true, true, Own::Denied, c.row, c.sandbox);
        // With net.cheats off: no cheat tools for anyone, the menu only as far as the same player has it on, in a Sandbox.
        const struct { bool owner; Own own; G::CheatRights on; } kWho[] = {
            {false, Own::Unset, u}, {false, Own::Allowed, a}, {false, Own::Denied, d}, {true, Own::Denied, o}};
        for (const auto& w : kWho) {
            const G::CheatRights x = G::DecideCheatRights(false, w.owner, w.own, c.row, c.sandbox);
            off = off && !x.cheats && x.sandboxMenu == (c.sandbox && w.on.sandboxMenu);
        }
        unset = unset && u.sandboxMenu == c.menu && u.cheats == c.cheats;
        allowed = allowed && a.sandboxMenu && a.cheats;
        denied = denied && !d.sandboxMenu && !d.cheats;
        owner = owner && o.sandboxMenu && o.cheats;
        // A spawn-menu ATV asks the menu's right in every world: outside Sandbox it must be the cheats right.
        if (!c.sandbox)
            oneOutside = oneOutside && u.sandboxMenu == u.cheats && a.sandboxMenu == a.cheats && d.sandboxMenu == d.cheats;
    }
    sink.Check(unset, "grants: with no answer of the host's, the row and the world's mode decide the cheats rights");
    sink.Check(allowed, "grants: a player the host allowed has both cheats rights, whatever the row and the world");
    sink.Check(denied, "grants: a player the host refused has neither cheats right, whatever the row and the world");
    sink.Check(owner, "grants: the host has both cheats rights whatever is set");
    sink.Check(oneOutside, "grants: outside a Sandbox world the two cheats rights are one");
    sink.Check(off, "grants: with net.cheats off nobody has the cheat tools, and the menu stands in a Sandbox world alone");
    sink.Check(G::CheatRowOfToken("yes") == Row::Yes && G::CheatRowOfToken("by_mode") == Row::ByMode &&
                   G::CheatRowOfToken("no") == Row::No && G::CheatRowOfToken("1") == Row::No &&
                   G::CheatRowOfToken("") == Row::No,
               "grants: a token names its row, and anything else is No");
    const G::Entry& menu = G::kProjected[static_cast<size_t>(G::Projected::SandboxMenu)];
    const G::Entry& cheats = G::kProjected[static_cast<size_t>(G::Projected::Cheats)];
    sink.Check(std::string_view(menu.node) == cheats.node && menu.origin == G::Origin::SharedNode,
               "grants: the Sandbox menu's bit is of the cheats node and declares none");
}

}  // namespace

void RunGrantsCases(CheckSink& sink) {
    namespace G = grants;
    namespace CR = coop::cheats::rights;
    sink.Check(CR::DefaultUnderCheats("multivoid.tp", true, false) &&
                   CR::DefaultUnderCheats("multivoid.dev.local.freecam", true, false) &&
                   !CR::DefaultUnderCheats("multivoid.tp", false, false) &&
                   !CR::DefaultUnderCheats("multivoid.dev.local.freecam", false, false),
               "grants: the teleport and the camera are a player's by default exactly with the cheats");
    sink.Check(!CR::DefaultUnderCheats("multivoid.tphere", true, false) &&
                   !CR::DefaultUnderCheats("multivoid.lightning", true, false) &&
                   !CR::DefaultUnderCheats("multivoid.dev.local.hud", true, false) &&
                   CR::DefaultUnderCheats("multivoid.command.help", false, true),
               "grants: every other node keeps its declared default");
    constexpr uint32_t kSerial = 3;
    constexpr uint32_t kHudOnly = 1u << static_cast<uint32_t>(G::Projected::Hud);
    const uint64_t word = G::Pack(kSerial, kHudOnly);

    sink.Check(G::ReadBit(word, kSerial, false, G::Projected::Hud), "grants: an equal serial reads a set bit");
    sink.Check(!G::ReadBit(word, kSerial, false, G::Projected::Freecam),
               "grants: an equal serial reads a clear bit");
    sink.Check(G::ReadBit(word, kSerial + 1, true, G::Projected::Freecam),
               "grants: another serial reads true on the host");
    sink.Check(!G::ReadBit(word, kSerial + 1, false, G::Projected::Hud),
               "grants: another serial reads false on a client");
    sink.Check(!G::ReadBit(G::Pack(0, 0xFu), 1, false, G::Projected::Hud),
               "grants: serial 0 with every bit set reads false on a client");

    constexpr int64_t kEarliest = 500;
    const G::DueState last{7, kSerial, kEarliest};
    sink.Check(G::Due(last, 8, kSerial, 100), "grants: a changed revision is due");
    sink.Check(G::Due(last, 7, kSerial + 1, 100), "grants: a changed serial is due");
    sink.Check(G::Due(last, 7, kSerial, kEarliest + 1), "grants: past the earliest expiry is due");
    sink.Check(!G::Due(last, 7, kSerial, kEarliest), "grants: at the earliest expiry is not yet due");
    sink.Check(!G::Due(G::DueState{7, kSerial, 0}, 7, kSerial, 1'000'000),
               "grants: no expiry and nothing changed is never due");

    sink.Check(G::MergeEarliest(0, 5) == 5, "grants: merging none with 5 is 5");
    sink.Check(G::MergeEarliest(7, 5) == 5, "grants: merging 7 with 5 is 5");
    sink.Check(G::MergeEarliest(5, 0) == 5, "grants: merging 5 with none is 5");

    bool defaultsRight = true;
    for (size_t i = 0; i < static_cast<size_t>(G::Projected::Count); ++i) {
        const G::Entry& e = G::kProjected[i];
        const bool granted = e.origin == G::Origin::Gameplay || std::string_view(e.node) == "multivoid.plate.hide";
        if (e.defaultGranted != granted) defaultsRight = false;
    }
    sink.Check(defaultsRight,
               "grants: granted by default are multivoid.plate.hide and the gameplay nodes, and no other bit's node");

    RunCheatRightsCases(sink);
}

}  // namespace coop::permissions
