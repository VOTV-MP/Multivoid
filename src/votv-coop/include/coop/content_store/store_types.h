// coop/content_store/store_types.h -- the values the store's face and its parts pass: a file's id, what a kind's check made of
// it, the hash handed in, a read's answer and what the store holds now. See coop/content_store/content_store.h.

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>

namespace coop::content_store {

// The same type coop/content_fetch names Id.
using Id = std::array<uint8_t, 32>;

// What a kind's check made of a kept file: the product, or the rule the bytes broke (a static string).
struct Product {
    std::shared_ptr<void> product;
    const char*           refusal = nullptr;
};

// Runs on the store's thread, with the bytes hashed to the id already. Pure.
using CheckFn = std::function<Product(const Id&, const uint8_t*, size_t)>;

// The hash a file is named by (SHA-256), given to the store by who starts it, so it takes nothing of the net layer. False:
// the hash did not run. Any thread.
using HashFn = bool (*)(const void* data, size_t len, uint8_t out[32]);

enum class Answer : uint8_t { Product, Miss, Refused };

struct Done {
    uint64_t ticket = 0;
    Answer   answer = Answer::Miss;
    Product  product;
};

enum class State : uint8_t { Off, Scanning, On };

struct Now {
    size_t                  files = 0;
    uint64_t                bytes = 0;   // of the files themselves, not as the bound counts them
    std::optional<uint64_t> bound;
    State                   state = State::Off;
    size_t                  writes = 0;    // queued or in hand
    uint32_t                dropped = 0;   // not kept for the line of waiting writes
    uint32_t                hashMisses = 0;   // reads of a kept file that did not hash to its name
};

}  // namespace coop::content_store
