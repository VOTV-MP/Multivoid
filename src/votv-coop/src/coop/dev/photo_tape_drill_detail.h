// coop/dev/photo_tape_drill_detail.h (the src tree, private) -- what the photo/tape drill's files share: photo_tape_drill
// (the log, chat, verdict, reads and tick), photo_tape_drill_host and photo_tape_drill_client (the peers' steps). Nothing
// outside coop/dev includes it.

#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace coop::net { class Session; }

namespace coop::dev::photo_tape_drill::detail {

constexpr const char* kPrefix = "pt ";
constexpr const char* kTag = "photo-tape";
constexpr uint64_t kBoundMs = 120000;      // a step that waits this long for its event says INVALID and stops
constexpr uint64_t kWalkBoundMs = 300000;  // a walk, the director's own deadline included
constexpr uint64_t kJoinBoundMs = 420000;  // a peer's boot, join and world load
constexpr int kWalkDeadlineS = 240;
constexpr float kStandCm = 120.f;          // the director's stop at the bottle, flat; the host's reach is 200 and more
constexpr float kAheadCm = 250.f;          // the host's drops, before it
constexpr float kFarUpCm = 2000.f;         // the forged arm's bottle, frozen this far above the host

constexpr const wchar_t* kTapeRow = L"office_tape";
constexpr const wchar_t* kTapeCls = L"prop_officetape_C";
constexpr const wchar_t* kCamRow = L"printcam";
constexpr const wchar_t* kCamCls = L"prop_digcam_print_C";
constexpr const wchar_t* kBottleCls = L"prop_emptyBottle_C";
constexpr const wchar_t* kPaperCls = L"prop_notebook_paper_C";

enum class Arm : uint8_t { Off, Tape, TapeForged, Photo, PhotoForged, PhotoJoin };
Arm ArmOf();

// ---- photo_tape_drill.cpp -----------------------------------------------------------------------------------------------

void Fact(const char* fmt, ...);
void Say(const std::string& line);
bool Seen(const std::string& line);
bool Rest(const std::string& prefix, std::string* rest);
void Invalid(const char* why);
void Fail(const char* fmt, ...);
void Pass(const char* why);
void Finish();  // this peer's steps are over with no verdict of its own
void Go();      // a step starts: its bound runs from now
bool Late(const char* why, uint64_t boundMs = kBoundMs);  // true when the step waited past its bound (INVALID said)
bool PeerFailed();

// The `n` numbers a chat line carries; false when it carries fewer or one is not a finite number.
bool Numbers(const std::string& rest, double* out, int n);
// The prop's physics impact health here, or -1 when it does not read; written in place.
float Health(void* prop);
bool SetHealth(void* prop, float h);
// The live prop copy of an element id here, or null.
void* PropOf(uint32_t eid);
uint32_t EidOf(void* actor);
// The local player's left click with the item: the item's playerHandUse_LMB, as a press runs it.
bool Click(void* item);
// A paper into the local player's pocket, the game's own putObjectInventory2. False when it did not take.
bool PocketPaper();
// A picture's FNV-1a hash, 0 when the entry does not read (`phys`: photos_phys, else the gallery).
uint32_t PictureHash(bool phys, int32_t index);
bool Near(float a, float b);

void ResetAll();

// ---- photo_tape_drill_host.cpp ------------------------------------------------------------------------------------------

void HostStep(coop::net::Session& s);
void ResetHost();

// ---- photo_tape_drill_client.cpp ----------------------------------------------------------------------------------------

void ClientStep(coop::net::Session& s);
void ResetClient();

}  // namespace coop::dev::photo_tape_drill::detail
