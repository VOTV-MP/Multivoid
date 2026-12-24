// coop/dev/drill_peer.cpp -- see coop/dev/drill_peer.h.

#include "coop/dev/drill_peer.h"

#include "coop/net/session.h"
#include "coop/props/join_membership_sweep.h"
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"

#include "harness/session_runtime.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"

#include <filesystem>
#include <fstream>
#include <string>

namespace coop::dev::drill_peer {

bool ClientSettled() {
    return coop::net_pump::HasAnnouncedWorldReady() &&
           coop::join_progress::CurrentPhase() == coop::join_progress::Phase::Idle && coop::net_pump::IsWorldSettled() &&
           coop::join_membership_sweep::HasLoadTailQuiesced();
}

void LeaveForRejoin(const char* why) {
    ue_wrap::game_thread::Post([why] {
        auto& session = harness::session_runtime::Session();
        if (session.running()) coop::net_pump::FleeAfterGameTravel(session, why);
    });
}

uint64_t LogSize() {
    ue_wrap::log::Flush();
    std::ifstream f(std::filesystem::path(ue_wrap::log::CurrentPath()), std::ios::binary | std::ios::ate);
    return f ? static_cast<uint64_t>(f.tellg()) : 0;
}

bool LineSince(uint64_t from, const char* needle, std::string& line) {
    ue_wrap::log::Flush();
    std::ifstream f(std::filesystem::path(ue_wrap::log::CurrentPath()), std::ios::binary);
    f.seekg(static_cast<std::streamoff>(from));
    for (std::string read; std::getline(f, read);)
        if (read.find(needle) != std::string::npos) {
            line = read;
            return true;
        }
    return false;
}

bool LoggedSince(uint64_t from, const char* needle) {
    std::string line;
    return LineSince(from, needle, line);
}

}  // namespace coop::dev::drill_peer
