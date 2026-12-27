// coop/content_policy/server_answer.h -- what a player has said for one kind of a server's content, as the
// server memory keeps it (coop/content_policy/server_memory.h).

#pragma once

#include <cstdint>

namespace coop::content_policy::server_memory {

enum class Answer : uint8_t { Unasked, Yes, No };

}  // namespace coop::content_policy::server_memory
