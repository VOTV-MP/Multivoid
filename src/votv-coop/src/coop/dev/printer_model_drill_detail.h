// coop/dev/printer_model_drill_detail.h (the src tree, private) -- what the printer model drill's files share:
// printer_model_drill (the log, chat, verdict, the objects' shape and the tick), printer_model_drill_fixtures (the models and
// the picture the host writes), printer_model_drill_host and printer_model_drill_client (the two peers' steps). Nothing
// outside coop/dev includes it.

#pragma once

#include "ue_wrap/core/types.h"
#include "ue_wrap/devices/printed_model.h"

#include <cstdint>
#include <string>

namespace coop::net { class Session; }

namespace coop::dev::printer_model_drill::detail {

constexpr const char* kPrefix = "pm ";
constexpr const char* kTag = "printer-model-drill";
constexpr uint64_t kBoundMs = 180000;         // a step that waits this long for its event says INVALID and stops
constexpr uint64_t kJoinBoundMs = 420000;     // a peer's boot, join and world load, or a rejoin's
constexpr uint64_t kPrintBoundMs = 900000;    // a print's own length: the game's
constexpr int kFollowTicks = 600;             // game ticks an effect may take once its cause has happened
constexpr int kSettleTicks = 30;              // game ticks before a settled thing is read again
constexpr float kTolCm = 1.f;                 // bounds here against the host's
constexpr int kModelSections = 2;             // a fixture model's: its obj holds two usemtl runs
// The half side of model a, the one printed. A print draws each 2.5 cm layer of the model line by line, so its length
// grows with about the cube of the side: 156 s were measured at 32 cm, and 12 cm comes out near a tenth of that.
constexpr float kPrintedHalfCm = 6.f;
constexpr int kEditedLamp = 2000;             // off: model a's lamp as the host rewrites it before the guest's ask

enum class Arm : uint8_t { None, Print, Join, Off, Bad, Late };
Arm ArmOf();
int Life();                                   // the guest's: 2 after its rejoin

// ---- printer_model_drill.cpp ------------------------------------------------------------------------------------------------

void Tick(coop::net::Session* session);
void Disconnected();

void Fact(const char* fmt, ...);
void Say(const std::string& line);
bool Seen(const std::string& line);
bool Rest(const std::string& prefix, std::string* rest);
// The verdicts: the peer that finds one says it, tells the other and takes back what it made.
void Invalid(const char* fmt, ...);
void Fail(const char* fmt, ...);
void Pass(const char* why);
void Finish();                                // this peer's steps are over with no verdict of its own
bool Ended();
void Go();                                    // a step starts: the bound counts from here
bool Late(const char* why, uint64_t boundMs = kBoundMs);

// The live actor of an element id, or null.
void* ActorOfEid(uint32_t eid);
// What the engine holds of a printed object.
struct Shape {
    ue_wrap::printed_model::State s;
    ue_wrap::FVector half{}, centre{};
};
bool ReadShape(void* actor, Shape& out);
// The printer actor's `mesh` component, the one a job's model or box is drawn on.
void* PrinterMesh(void* printer);

// One of the host's objects, named to the guest: its element, the model's folder hash and the model's name.
struct Object {
    uint32_t eid = 0;
    uint64_t hash = 0;
    std::wstring name;
};
// Said by the host under a one-letter tag, with the shape the host holds of it; the tag is new at each saying.
void SayObject(char tag, uint32_t eid, const std::wstring& model);
bool ReadObject(char tag, Object& out);
// False while the host's shape of `tag` is not all in; else `diff` names what differs from `here`, empty when nothing does.
bool DiffShape(char tag, const Shape& here, std::string* diff);

// ---- printer_model_drill_fixtures.cpp ---------------------------------------------------------------------------------------

// The model name of a key: pmd<this process id><key>, so no two runs' files are the same bytes.
std::wstring ModelName(const char* key);
// The rig's asset folder, checked, with back slashes alone (the writers take no others). False with INVALID said.
bool RigFolder(std::wstring& root);
// Removes what a killed run left in the rig's printer folder (the folders pmd<digit>...).
void SweepModels(const std::wstring& rigRoot);
// A two-material cube with its mtl, two pictures with a pHYs chunk and a lamp cfg of `lamp` candela. False with INVALID
// said.
bool WriteModel(const std::wstring& rigRoot, const char* key, int lamp, float halfCm = 16.f);
bool WriteLamp(const std::wstring& rigRoot, const char* key, int lamp);
// A picture hung on a frame the host spawns, ticked: 0 working, 1 hung, -1 INVALID said.
int HangPicture(const std::wstring& rigRoot);
// The models and the picture this process wrote go.
void RemoveFixtures();

// ---- printer_model_drill_host.cpp and _client.cpp ----------------------------------------------------------------------------

void HostStep(coop::net::Session& s);
// The print arm's guest left after its second model: the host goes on alone. False when the arm is not there.
bool HostGuestLeft();
void HostCleanup();
void ResetHost();
// The late arm's host half, printer_model_drill_host_late.cpp.
void HostLateStep(coop::net::Session& s);
// The guest left, put out by the arm or not; true: the drill runs on.
bool HostLateGuestLeft();
void ResetHostLate();

// ---- printer_model_drill_hands.cpp ----------------------------------------------------------------------------------------------

// The late arm's hands, both peers' (hands.cpp says the order): one printed object, `eid` here, taken in turn and then at
// one instant. True once this peer's part is over with nothing wrong; false while it runs and with a verdict said.
bool HandsStep(uint32_t eid);
void HandsCleanup();
void ResetHands();

void ClientStep();
void ClientCleanup();
void ResetClient();

}  // namespace coop::dev::printer_model_drill::detail
