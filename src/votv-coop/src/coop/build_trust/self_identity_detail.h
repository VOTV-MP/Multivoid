// coop/build_trust/self_identity_detail.h -- what self_identity.cpp shares with build_claim.cpp. Private to
// the folder; the module's public surface is coop/build_trust/build_trust.h.

#pragma once

#include "coop/build_trust/build_trust.h"

#include <cstddef>
#include <cstdint>
#include <string>

namespace coop::build_trust {

// The signature file at `sigPath`, whole, into *text. NoSigFile when it does not exist, SigMalformed when
// it cannot be read or is over 1 KiB; SigPresent means *text holds the file.
SelfStep ReadSigText(const std::wstring& sigPath, std::string* text);

std::string HexLower(const uint8_t* p, size_t n);  // 2n lowercase hex

}  // namespace coop::build_trust
