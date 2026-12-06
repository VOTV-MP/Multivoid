// coop/net/sha256.h -- SHA-256 of a byte range, through the Windows CNG provider: the one hash the mod names content by (a custom
// picture's id is the SHA-256 of its bytes). The public face of the net library's identity primitives, so a module outside net
// never includes a private source of it. Pure Win32, no engine and no state; any thread.

#pragma once

#include <cstddef>
#include <cstdint>

namespace coop::net {

// `out` receives the 32-byte digest of `data[0..len)`. False only when the provider refused.
bool Sha256(const void* data, size_t len, uint8_t out[32]);

}  // namespace coop::net
