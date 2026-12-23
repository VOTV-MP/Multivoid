// coop/permissions/rights_told.h -- what a guest is told of the rights the host gives and takes: one line in this
// machine's language, from the bits it is sent (coop/permissions/rights_lines.h names them). Only the lines of the
// rights table are told here; the cheats and the nameplate have their own words.
//
// Once the own world is up, a change is said as it arrives: "You may now: ..." and "You may no longer: ...". At the
// join, what differs from a player the host said nothing about is said in the same way: "You may: ..." and "You may
// not: ...", or nothing. Client only. Game thread only.
#pragma once

#include <cstdint>
#include <string>

namespace coop::net { class Session; }

namespace coop::permissions::rights_told {

// Once, from the harness at boot, before any session: the process's one Session.
void Install(coop::net::Session* session);

// Adds a word to a list in this machine's language, with the comma the language puts between two of them.
void Append(std::string& list, const char* word);

// The guest's words for the rights whose bits `bits` holds, in the table's order, in this machine's language.
std::string Phrases(uint32_t bits);

// [dev] The drill's red: nothing is said while on. And how many lines were said, and the last one.
void DevSetOff(bool off);
uint32_t DevSaidCount();
std::string DevLastSaid();

}  // namespace coop::permissions::rights_told
