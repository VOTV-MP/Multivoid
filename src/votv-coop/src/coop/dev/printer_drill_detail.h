// coop/dev/printer_drill_detail.h (the src tree, private) -- what the printer drill's files share: printer_drill (the log, chat,
// verdict, reads and tick), printer_drill_host and printer_drill_client (the two peers' steps). Nothing outside coop/dev
// includes it.

#pragma once

#include "coop/element/registry.h"

#include <cstdint>
#include <string>
#include <vector>

namespace coop::net { class Session; }

namespace coop::dev::printer_drill::detail {

constexpr const char* kPrefix = "pr ";
constexpr const char* kTag = "printer-drill";
constexpr const wchar_t* kModel = L"mvtest";            // the fixture's model folder, in the rig's asset folder
constexpr uint64_t kBoundMs = 180000;                   // a step that waits this long for its event says INVALID and stops
constexpr uint64_t kWalkBoundMs = 480000;               // a walk, the director's own deadline included
constexpr uint64_t kJoinBoundMs = 420000;               // a peer's boot, join and world load, or a rejoin's
constexpr uint64_t kPrintBoundMs = 900000;              // a print's own length: the game's, on the host's frame times
constexpr int kWalkDeadlineS = 420;
constexpr float kWalkReachCm = 400.f;                   // the director's stop at the printer, flat; the host's reach is 800
constexpr float kTolCm = 5.f;                           // a sample against the host's at the same number

enum class Arm : uint8_t { Off, HostPrint, ClientPrint, ClientPrintRevoked, StandIn, StandInDiffers, JoinMid };
Arm ArmOf();
bool ClientPrints(Arm a);
bool StandIn(Arm a);

// ---- printer_drill.cpp ------------------------------------------------------------------------------------------------------

void Fact(const char* fmt, ...);
void Say(const std::string& line);
bool Seen(const std::string& line);
bool Rest(const std::string& prefix, std::string* rest);
void Rests(const std::string& prefix, std::vector<std::string>* rests);
void Invalid(const char* why);
void Fail(const char* fmt, ...);
void Pass(const char* why);
// The peer's own steps are over with no verdict of its own (the host says it).
void Finish();
void Go();
// True when the step has waited past `boundMs` (INVALID said).
bool Late(const char* why, uint64_t boundMs = kBoundMs);
bool PeerFailed();

// The first live printer that holds an element id, and that id.
void* PrinterWithEid(uint32_t* eidOut);
int CountLive(const wchar_t* cls);
// The Custom Content rule checked on and the game's asset folder checked to be the rig's (the row rig_asset_folder), the fixture model there:
// false with INVALID said. Game thread; each peer's first step, before any print.
bool PrepareAssets();
bool CallNoArgs(void* obj, const wchar_t* fn);
// The `n` space-separated numbers a chat line carries; false when it carries fewer or one is not a finite number.
bool Numbers(const std::string& rest, double* out, int n);
// A player's pick of `model` on the screen at that printer, and a pick followed by the print button.
bool Select(void* printer, const std::wstring& model);
bool Press(void* printer, const std::wstring& model);
// The host's guest in slot 1 is up and its join settled; the client's own world is announced and its cover gone.
bool HostMayStart(coop::net::Session& s);
bool ClientMayStart();
// A printer two metres before the host's player and `asideCm` to its side. Null when it did not spawn.
void* SpawnPrinter(float asideCm = 0.f);
void ResetAll();

// ---- printer_drill_host.cpp -------------------------------------------------------------------------------------------------

void HostStep(coop::net::Session& s);
// The node the client-print arms touch is put back.
void HostCleanup();
void ResetHost();

// ---- printer_drill_client.cpp -----------------------------------------------------------------------------------------------

void ClientStep();
void ResetClient();

}  // namespace coop::dev::printer_drill::detail
