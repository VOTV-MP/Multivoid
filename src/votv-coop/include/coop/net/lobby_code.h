// coop/net/lobby_code.h -- a game code as the joiner meets it: what the typed text must be to be sent, what each answer of the
// server list means, and the one seam that can hold the join back. The wire half is LobbyClient::JoinByCode and the session
// half is session_manager::JoinByCode; this file is the pure part both rest on, so a selftest can drive it with no network.
//
// The server list normalises a code itself and refuses anything off its alphabet, so the client only CLASSIFIES: it sends a
// text the list could not call a code never, and says so on the spot. A code is a capability (anyone holding it finds the
// game, and for a port forwarding game its IP), so none of these functions logs one.

#pragma once

#include "coop/net/end_reason.h"
#include "coop/net/master_slots.h"
#include "l10n/mark.h"

#include <optional>
#include <string>

namespace coop::net::lobby_code {

// The texts a window shows when it will not send. English literals, marked for the template; the window looks them up where it
// draws them.
inline constexpr const char* kNotACode =
    L10N_MARK("That is not a game code: 8 letters and digits, like ABCD-2345");
inline constexpr const char* kNoCustomList = L10N_MARK("No custom master server is set");
inline constexpr const char* kNoServerList = L10N_MARK("No server list address is set");
inline constexpr const char* kInsecureList = L10N_MARK("Codes need a secure server list address");

// The 8 characters the server list is to be sent for the typed `text`, or nullopt when the text is no code. Trimmed, ASCII
// only, upper-cased, one dash allowed at the fifth place, and exactly 8 characters of the codes' alphabet (the digits 2-9 and
// the letters but I and O). Pure; never logs.
std::optional<std::string> NormaliseForSend(const std::string& text);

// What holds a join by code back for the selected slot's `why` (master_slots::Reason): OnlineServicesOff for the Public list
// while the Online services switch is off, None for everything else (the Custom list never reads the switch). Pure.
EndReason RefusalFor(master_slots::OffReason why);

// Why a join by code cannot be made on this machine right now: the refusal for the SELECTED slot (None when the join can be
// made). The window and the session door both ask before anything is sent.
EndReason CodeJoinRefusalReason();

// Why the selected master cannot be sent a code, as the text the player reads, or empty when it can: no address at all
// (`slotIndex` is master_slots' index of the selected slot), or an address that would carry the code in clear off this machine.
std::string MasterProblem(const std::string& masterUrl, int slotIndex);

// The refusal a server list's answer to a join by code means: its HTTP status and error word as LobbyClient::JoinByCode reads
// them. A word or status nobody maps (a network failure, a 5xx, an empty answer) is MasterUnreachable, the one row for it.
EndReason ReasonOf(int status, const std::string& error);

// The pure parts' own check, once per process: the classifier's table, the answer mapping, the loopback rule, the old-master
// shape, and that driving them leaves no piece of a typed code in any log line. Logs; true when every check passed.
bool RunSelftest();

}  // namespace coop::net::lobby_code
