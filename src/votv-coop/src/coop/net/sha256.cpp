// coop/net/sha256.cpp -- see coop/net/sha256.h.

#include "coop/net/sha256.h"

#include "identity_crypto.h"  // co-located: the CNG hash the identity is built with

namespace coop::net {

bool Sha256(const void* data, size_t len, uint8_t out[32]) { return identity_crypto::Sha256(data, len, out); }

}  // namespace coop::net
