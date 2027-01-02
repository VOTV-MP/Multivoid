// coop/items/money_counts_seams.h -- the host's seams that feed coop/items/money_counts. Co-located private header.

#pragma once

namespace coop::money_counts::detail {

// Subscribes the judged take of a world prop and the accepted births of drop intents. Once per process.
void InstallSeams();

}  // namespace coop::money_counts::detail
