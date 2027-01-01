// coop/dev/drill_waits.h -- [dev] what a drill's half waits for, said when the reason changes and once more when it has
// stood for kLateMs. The rig ends a run whose drill has been silent for its --stall-limit: the last line is then the
// reason. Game thread.
#pragma once

#include "coop/net/net_clock.h"
#include "ue_wrap/core/log.h"

#include <cstdint>
#include <cstring>

namespace coop::dev {

class DrillWaits {
public:
    // `tag` as the drill's own lines carry it, without the brackets.
    explicit DrillWaits(const char* tag) : tag_(tag) {}

    // `why`: a text that lives as long as the program. True once per reason, when it has stood for kLateMs: the caller
    // adds what it reads.
    bool For(const char* why) {
        const uint64_t now = coop::net::NowMs();
        if (!why_ || std::strcmp(why, why_) != 0) {
            why_ = why;
            since_ = now;
            late_ = false;
            UE_LOGI("[%s] waits: %s", tag_, why);
            return false;
        }
        if (late_ || now - since_ < kLateMs) return false;
        late_ = true;
        UE_LOGI("[%s] still waits: %s", tag_, why);
        return true;
    }

    // Nothing is waited for: the same reason is said again when it comes back.
    void Over() { why_ = nullptr; }

private:
    static constexpr uint64_t kLateMs = 20000;
    const char* tag_;
    const char* why_ = nullptr;
    uint64_t since_ = 0;
    bool late_ = false;
};

}  // namespace coop::dev
