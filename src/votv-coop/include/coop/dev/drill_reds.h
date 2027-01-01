// coop/dev/drill_reds.h -- [dev] the red arms of a drill that judges step by step: which are armed across the peers, which
// were seen, and what a check that fails means under them. Game thread.

#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

namespace coop::dev {

struct DrillReds {
    // `tag` as the drill's own lines carry it, without the brackets; `names` one a bit, from bit 0.
    DrillReds(const char* tag, const char* const* names, size_t count) : tag_(tag), names_(names), count_(count) {}

    uint32_t armed = 0, seen = 0;

    std::string List(uint32_t bits) const;  // the names of `bits`, comma separated

    // Held: the check passed. Shown: it failed, an armed red explains it and others are still to be seen. Fail: no
    // armed red explains it. AllSeen: it failed, and with it every armed red has been seen.
    enum class Result { Held, Shown, Fail, AllSeen };

    // One check of `step`, logged. `explains`: the reds whose damage a failure like this is.
    Result Check(const char* step, uint32_t explains, bool ok, const char* text);

private:
    const char* tag_;
    const char* const* names_;
    size_t count_;
};

}  // namespace coop::dev
