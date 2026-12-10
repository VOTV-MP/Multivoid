// coop/net/crc32.h -- CRC-32 (IEEE 802.3, the zlib polynomial), table-driven. The checksum of the bulk stream
// (coop/net/bulk) and of the save slot's torn-read guard (coop/save/slot_file_read): an integrity check against
// accident on both sides of the wire, never authentication. Any thread.

#pragma once

#include <cstddef>
#include <cstdint>

namespace coop::net {

uint32_t Crc32(const uint8_t* data, size_t len);

}  // namespace coop::net
