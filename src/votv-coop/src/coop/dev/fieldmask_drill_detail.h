// coop/dev/fieldmask_drill_detail.h -- what the record field-mask drill's files share (fieldmask_drill.cpp, _fields, _host,
// _peers). Dev only; see coop/dev/fieldmask_drill.h.

#pragma once

#include "coop/session/rig_verdict.h"

#include <cstdint>
#include <string>

namespace coop::net { class Session; }

namespace coop::dev::fieldmask_drill::detail {

enum class Arm { Off, Camera, Kerfus, Drop, ClientKeep };
enum class Who { Host, Client, Observer };

// The step bound: a step that waits this many ticks for its event says INVALID and ends. It never decides a PASS or a FAIL.
inline constexpr int kBoundTicks = 3600;
// The drop arm: each of the client's four steps gets this many ticks, and the host waits for the dropper's line for their sum and
// a margin, so a stalled client says its own step's reason (c-invalid) before the host's bound can hide it.
inline constexpr int kDropStepTicks = 900;
inline constexpr int kDropHostTicks = 4 * kDropStepTicks + 600;
// A value no game path writes into a kerfus's energy (the game keeps it in 0..100), and the camera's riding name the same way.
inline constexpr float kForgedEnergy = 777.f;
inline constexpr const wchar_t* kForgedName = L"fmk-forged";
// Energy drains by the world delta over 30 a tick (0.03 a second): two reads of the same kerfus within a few seconds
// agree to well under this, and a forged or emptied value is far outside it.
inline constexpr float kEnergyEps = 5.f;
// The drop arm's hand item: list_props' row of the camera and its class leaf.
inline constexpr const wchar_t* kCameraRow = L"cam_b";
inline constexpr const wchar_t* kCameraClass = L"prop_camera_bad_C";
// The clientkeep arm's subject: a plain prop whose getData files [opened, fired] at bools[1], claimed by no lane and written on a
// client by none.
inline constexpr const wchar_t* kGunClass = L"prop_arirGun_C";

// The owned fields of one peer's copy: two bools (the camera's active and isLight, the kerfus's active and searching), the
// kerfus's energy, and the camera's riding name.
struct Owned {
    bool         ok = false;
    int          a = 0, b = 0;
    float        e = 0.f;
    std::wstring name;
};

// One land of a record on this peer's copy of a prop of the arm's class: its key, and the owned fields read right after.
struct Land {
    std::wstring key;
    Owned        o;
};

// ---- fieldmask_drill.cpp: the arm, the log, the chat, the verdict and the land log ----
Arm ArmOf();
const char* TagOf(Arm arm);
Who WhoAmI();
extern int g_stepTicks;

void Fact(const char* fmt, ...);
void Say(const std::string& line);
bool Seen(const std::string& line);
bool Rest(const std::string& prefix, std::string* out);   // the text after `prefix` of the last line that starts with it
bool Late(const char* why, int bound = kBoundTicks);   // true when the step's bound ran out (the step has said INVALID)
void Invalid(const char* why);   // the host says INVALID and ends the drill; a client tells the host, which says it
void Verdict(coop::rig_verdict::Outcome outcome, const char* fmt, ...);   // the HOST's verdict line; ends the drill
void Go(int& step, int next);

int LandCount(const std::wstring& key);
const Land* NthLand(const std::wstring& key, int n);   // the n-th land of `key` since the drill began, 1 first; null before it
const Land* LastLand(const std::wstring& key);

// ---- fieldmask_drill_fields.cpp: the arm's class and its owned fields ----
bool IsKerfusArm();
bool IsGunArm();                                      // the clientkeep arm (its subject is a prop_arirGun_C)
void DeclareClaims();                                 // the clientkeep arm's claims on the gun class, on every peer
bool IsSubject(void* actor);                        // an actor of the arm's class (the camera class for the drop arm)
bool Read(void* actor, Owned& out);                   // false when a field does not read
bool WriteForged(void* actor, const Owned& host);     // every owned field to a value `host` does not hold, and the riding name
bool WriteBits(void* actor, bool a, bool b);          // the two bools alone
bool Same(const Owned& got, const Owned& want);       // the owned fields agree: both bools, and the kerfus's energy within kEnergyEps
bool Forged(const Owned& got, const Owned& want);     // WriteForged's values are on `got`: the bools opposite, the energy forged
std::string Text(const Owned& o);
void* SpawnSubject(void* me);                         // the host's spawn of the arm's class ahead of its player; null on failure
std::string Narrow(const std::wstring& w);
std::wstring Widen(const std::string& s);
bool ParseRef(const std::string& text, std::wstring* key, Owned* out);   // "<key> <a> <b> [<e>]"
bool ParseOwned(const std::string& text, Owned* out);                     // "<a> <b> [<e>]"
std::string RefText(const std::wstring& key, const Owned& o);

// ---- the steps ----
void HostStep(coop::net::Session& s);
void HostReset();
void PeerStep(coop::net::Session& s);   // the client or the observer
void PeerOnLand(const Land& l);         // the observer's check of every land after the host's ref line
void PeerReset();

}  // namespace coop::dev::fieldmask_drill::detail
