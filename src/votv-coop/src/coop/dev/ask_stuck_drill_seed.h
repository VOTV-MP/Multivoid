// coop/dev/ask_stuck_drill_seed.h -- what the two halves of the joiner's seed arm share (private to them): the rows'
// numbers and names, the meadow database's three rows and the lanes' polls.

#pragma once

#include "ask_stuck_drill_detail.h"

#include "coop/dev/meadow_selftest_rows.h"

#include <cstdint>
#include <string>

namespace coop::dev::ask_stuck_drill::detail::seed {

inline constexpr int kFillSignals = 256;   // the lists' size before leg once, which the flush then walks
inline constexpr int kFillMails = 60;
inline constexpr int kBaseRows = 10;       // leg owed: made before the guest leaves, so its save holds them
inline constexpr int kOwedRows = 20;       // and with those made between its cut and its ready
inline constexpr int kGuestSignals = 2;    // leg owed: the signals the guest makes, which wait on the host
// The host removes every numbered row whose number ends in 3.
inline bool Removed(int k) { return k % 10 == 3; }

// The meadow database's rows, the selftest's, each one content on both peers: the host's that the guest's save holds
// and loses, the host's made while the database is away, and the guest's own that waits.
inline constexpr auto kHostBase = meadow_selftest_rows::kA;
inline constexpr auto kHostNew = meadow_selftest_rows::kY;
inline constexpr auto kGuestRow = meadow_selftest_rows::kX;

// Saved signals and mails alike. A leg's numbered rows and its end row carry the leg; the end row also carries how
// many numbered rows that list was given. The first rows are no leg's.
std::wstring FillName(int k);
std::wstring LegPrefix(int leg);
std::wstring NumberedName(int leg, int k);
std::wstring EndName(int leg, int made);
std::wstring GuestName(int j);   // leg owed: the guest's own signals, j from 1

uint64_t Polls(bool mail);       // the lane's polls that left nothing unsent

void ResetGuestSteps();          // ask_stuck_drill_seed_guest.cpp: the guest's steps back to the first

}  // namespace coop::dev::ask_stuck_drill::detail::seed
