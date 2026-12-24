// coop/dev/helper_drill_detail.h -- what the two arms of coop/dev/helper_drill share: the seats, the words between the
// peers, the replies of this process's own commands, the verdict and the giving back. Private to the two files.

#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace coop::net { class Session; }

namespace coop::dev::helper_drill::detail {

inline constexpr const char* kTag = "helper-drill";
inline constexpr int kHelper = 1;
inline constexpr int kTarget = 2;
inline constexpr uint64_t kStepMs = 120000;  // a step waiting on another peer or a trip: INVALID only
inline constexpr uint64_t kBootMs = 420000;  // a step waiting for a game to start
inline constexpr const char* kHost = "helper-host: ";
inline constexpr const char* kG1 = "helper-g1: ";

// What both arms keep, cleared when the session ends.
struct Common {
    int step = 0;
    uint64_t stepAt = 0;
    bool done = false;
    std::string g1, g2;                // the two clients' ids (host)
    bool ready = false;                // the peer has said its first word, once a session
    std::vector<std::string> replies;  // what this process's commands were answered since they were last cleared
};
Common& C();

// The host's step, one on from here.
void Next();
// Whether the host's current step is older than `boundMs`: the bound only ever says INVALID.
bool StepTimedOut(uint64_t boundMs);

void Submit(const std::string& line);
bool Replied(const char* needle);
void Order(const char* word);            // the host's word to the clients
bool Ordered(const char* word);          // whether the host has said it
void Report(const std::string& words);   // the first client's word to the host
bool Said(const char* what, std::string* rest = nullptr);  // what the first client reported after `what`
// A reply cut to what a chat line holds comfortably.
inline std::string Short(const std::string& reply) { return reply.substr(0, 80); }

uint32_t Generation(int slot);
std::string Number(int slot);
// The second client's body stands here: it appears with the first pose, up to seconds after the seat is world-ready.
bool TargetStands();

// Every right the drill gave and its mute go back, by id, so an empty seat changes nothing.
void Restore();
void Fail(const std::string& why);
void Invalid(const std::string& why);
void Pass(const std::string& why);

// The bringfloor arm (helper_drill_bring.cpp), per peer.
void BringHostTick(coop::net::Session& s);
void BringHelperTick(coop::net::Session& s);
void BringTargetTick();
void BringReset();

}  // namespace coop::dev::helper_drill::detail
