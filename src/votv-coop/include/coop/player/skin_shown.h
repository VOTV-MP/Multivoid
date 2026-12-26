// coop/player/skin_shown.h -- what is shown on each OTHER player's body here: the pak they wear where it can be worn on
// this machine, or the host's skin file where its row stands, the player lets skins show and the file is made; else their
// backup, a shipped skin. A skin file of another player is never looked for in this player's own folder. The same code on
// the host and on a guest, and for a player with no body yet; the record it is made of is the roster ledger's (coop/net/skin_record.h). This machine's own body applies
// the same order (pick, backup, dr_kel) in coop/player/local_body.
// Unlike MTA: a player picks their own model; MTA's server sets it (CStaticFunctionDefinitions.cpp, SetElementModel).
// Unlike MTA: a model missing here falls back, where MTA's client refuses the packet (CPacketHandler.cpp).
// Game thread only.

#pragma once

#include "coop/net/skin_record.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace coop::skin_shown {

// What this machine knows of a pak name: whether it can be worn here, None for one not asked (past the bound).
enum class Verdict : uint8_t { None, Yes, No };

struct Shown {
    std::string name;      // the skin for the body; "" = nothing said, the stock body
    bool notHere = false;  // the pak or the server's skin they wear cannot be worn here
};

// Pure: nothing said -> ""; a pak with Yes -> the pak, a server's skin with Yes -> its body name; else the backup (a shipped skin is its own), dr_kel where that
// cannot be worn either (`backupHere`), `notHere` with No.
Shown ShownOf(const coop::net::SkinRecord& record, Verdict verdict, bool backupHere);

// The pak names asked for one occupant of a slot, bounded so one player cannot make this machine ask without end.
inline constexpr size_t kAskedNamesMax = 32;
struct AskedNames {
    std::vector<std::string> names;
    // True when `name` was asked already or there was room to add it. Pure.
    bool Admit(const std::string& name);
};

// The decided state of a slot's occupant.
struct State {
    coop::net::SkinRecord record;  // the record it was decided from
    std::string worn;              // the name that record says they wear
    std::string shown;             // the name on their body
    bool notHere = false;
    std::string title;             // the host's title of a server's skin they wear, "" without one
};

// The state of `slot`; an empty one for a vacated or a bad slot.
const State& Of(int slot);

// [dev] How often Converge ran, which a drill reads.
uint32_t Converges();

// Every occupied slot: decides a record that waited for its pace, asks again for a pak that was not here, and puts the
// shown name on a puppet that does not wear it. The handshake's 2 s converge calls it.
void Converge();

// The worn name, the shown name or `notHere` of a slot changed. Registered once per function.
using ChangedFn = void (*)(int slot);
void Subscribe(ChangedFn fn);

// Hears the ledger's records and slot replacements (InstallLedgerSubscribers), and what moves of the server's skin.
// Idempotent.
void Install();

// The boot selftest over the two pure rules (once per process): logs `skin_shown selftest: N/N PASS` or the first
// failing case. Returns the verdict.
bool RunSelftest();

}  // namespace coop::skin_shown
