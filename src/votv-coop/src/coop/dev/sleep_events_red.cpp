// coop/dev/sleep_events_red.cpp -- see coop/dev/sleep_events_red.h.

#include "coop/dev/sleep_events_red.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "ue_wrap/core/log.h"

namespace coop::dev::sleep_events_red {
namespace {

uint32_t Bit(Red red) { return 1u << static_cast<uint32_t>(red); }

struct Arm {
    Red                                    red;
    const ::coop::config_registry::FlagRow* row;
};

uint32_t Read() {
    const Arm arms[] = {
        {Red::NoWake, &coop::config_registry::rows::sleep_events_off},
        {Red::JoinOff, &coop::config_registry::rows::sleep_events_join_off},
        {Red::JudgeOff, &coop::config_registry::rows::sleep_events_judge_off},
        {Red::CopyOn, &coop::config_registry::rows::sleep_events_copy_on},
        {Red::LifeOff, &coop::config_registry::rows::sleep_events_life_off},
        {Red::PublishOff, &coop::config_registry::rows::sleep_events_publish_off},
        {Red::NearOff, &coop::config_registry::rows::sleep_events_near_off},
        {Red::WokenOff, &coop::config_registry::rows::sleep_events_woken_off},
        {Red::GoneOff, &coop::config_registry::rows::sleep_events_gone_off},
        {Red::LeaveOff, &coop::config_registry::rows::sleep_events_leave_off},
    };
    static_assert(sizeof(arms) / sizeof(arms[0]) == static_cast<size_t>(Red::Count), "one row per arm");
    uint32_t on = 0;
    for (const Arm& arm : arms) {
        if (!coop::config::ResolveFlag(*arm.row)) continue;
        on |= Bit(arm.red);
        UE_LOGW("sleep_events: red arm %u is on -- a part of the sleep events lane is broken on purpose",
                static_cast<unsigned>(arm.red));
    }
    return on;
}

}  // namespace

bool Is(Red red) {
    static const uint32_t on = Read();  // asked from hot paths, so the rows are read once
    return (on & Bit(red)) != 0;
}

}  // namespace coop::dev::sleep_events_red
