// coop/dev/virus_drill_detail.h -- [dev] what the virus screens' drill's two files share: virus_drill.cpp reads this
// machine's desk, watches its screens and runs the measure arm; virus_drill_run.cpp runs the run arm's steps on both
// peers. The run arm's host side and guest side are described in coop/dev/virus_drill.h.

#pragma once

#include <cstdint>
#include <string>

namespace coop::dev::virus_drill::detail {

inline constexpr int kScreens = 14;
inline constexpr int kBeginS = 60, kEndS = 60;  // bounds; past one, INVALID
inline constexpr int kBlackoutS = 150;          // the lockout lasts 60 s
inline constexpr int kArmS = kBlackoutS + 60;   // the host's wait for the guest's arm

struct Reading {
    int visible = -1;  // -1: the desk or its widget cannot be read
    float alpha = -1.f;
};
// How many death screens are visible, by each widget's own Visibility, and the panel's virusAlpha. Game thread.
Reading Read();

// One watch of this machine's screens, from the lane's counts at its start.
struct Watched {
    uint32_t begins0 = 0, ends0 = 0, sounds0 = 0, early0 = 0;
    int last = -1;    // the count last said
    int highest = 0;  // the highest count read before the end
};
const Watched& Watching();
void Sample();        // one reading; a line at each change of the count. Game thread.
bool EndHandled();    // an end was handled since the watch's start. Game thread.
// Waits for the blackout of the event before to be over and this desk's screens to be readable with none visible, then
// starts the watch from them; empty, or why not.
std::string ArmWatch();
// The desk's own virusEvent, the function its SAVE button calls for the signal named "virus". Game thread.
bool FireEvent();

// ---- the run arm ----
void RunHost();
std::string RunStep(const std::string& command);  // GUEST: one of the run arm's commands
bool Rejoined();                                  // GUEST: this process is the guest's second life
// GUEST, second life: says its desk stands, then takes the host's commands from its world-ready on.
void RunRejoined(std::string (*run)(int n, const std::string& command));

}  // namespace coop::dev::virus_drill::detail
