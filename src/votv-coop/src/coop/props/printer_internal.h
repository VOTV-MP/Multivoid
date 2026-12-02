// coop/props/printer_internal.h (the src tree, private) -- what the 3D printer lane's files share: printer_sync (install, tick, the watches),
// printed_object_host and printed_object_client (the printed objects), printer_job_host and printer_job_client (the print
// itself). Nothing outside coop/props includes it.

#pragma once

#include "coop/element/death_seam.h"
#include "coop/element/element.h"
#include "coop/net/protocol.h"
#include "ue_wrap/core/field_io.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/core/types.h"

#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace coop::net { class Session; }

namespace coop::printer_sync::detail {

constexpr float kReachCm = 800.f;
constexpr float kMovedCm = 2.f, kTurnedDeg = 3.f;

// This lane's own calls of the watched functions, which its gates let run. (Not the gate's fromOurCode: any other mod
// call, a probe's press included, is judged as the game's.)
inline bool g_ours = false;
struct Ours {
    bool was;
    Ours() : was(g_ours) { g_ours = true; }
    ~Ours() { g_ours = was; }
};

// The running session when it is connected, and the role it runs in.
coop::net::Session* Live();
bool IsHost();
bool IsClient();

// The classes of the lane, and whether an actor is a printer.
void* PrintedClass();
bool IsPrinter(void* actor);
std::vector<void*> AllPrinted();

inline int32_t Off(void* obj, const wchar_t* name) {
    return obj ? ue_wrap::reflection::FindPropertyOffset(ue_wrap::reflection::ClassOf(obj), name) : -1;
}
template <class T>
T Get(void* obj, const wchar_t* name, T dflt) {
    const int32_t o = Off(obj, name);
    return o >= 0 ? *reinterpret_cast<const T*>(static_cast<const char*>(obj) + o) : dflt;
}
template <class T>
void Put(void* obj, const wchar_t* name, T v) {
    const int32_t o = Off(obj, name);
    if (o >= 0) *reinterpret_cast<T*>(static_cast<char*>(obj) + o) = v;
}
inline std::wstring Str(void* obj, const wchar_t* name) {
    const int32_t o = Off(obj, name);
    return o >= 0 ? ue_wrap::field_io::ReadFStringAt(obj, o) : std::wstring();
}
std::wstring KeyOf(void* obj);

bool CallNoArgs(void* obj, const wchar_t* fn);
coop::element::ElementId EidOf(void* actor);
void* ActorOf(uint32_t eid);

// The game's own selectMesh on `printer` with `name`, run as this lane's (the gates let it through). False when it did not
// dispatch.
bool SelectMesh(void* printer, const std::wstring& name);

template <size_t M>
uint8_t PutText(char (&dst)[M], const std::string& s) {
    const size_t n = s.size() < M ? s.size() : M;
    std::memcpy(dst, s.data(), n);
    return static_cast<uint8_t>(n);
}
std::wstring TextOf(const char* s, uint8_t len, size_t max);

// Whether the puppet of `slot` stands within kReachCm of `actor`.
bool InReach(int slot, void* actor);

// ---- printed_object_host.cpp ----------------------------------------------------------------------------------

// HOST: the printed objects' enrolment scan and rest reads. Per pump tick.
void HostObjectsTick();
// HOST: a printed object the printer's tick has just finished spawning: its element exists from here, so the eid is known
// before its model loads. Nothing is sent.
void MintProduct(void* product);
// HOST: the product's model is loaded (the printer's own loadFromPrinter): its state is sent to every peer. The eid, or
// kInvalidId.
coop::element::ElementId AnnounceProduct(void* product);
// HOST: every tracked printed object, to a joiner.
void SendObjects(int slot);
void ResetHostObjects();

// ---- printed_object_client.cpp --------------------------------------------------------------------------------

ue_wrap::script_gate::Verdict OnLoadPre(const ue_wrap::script_gate::Call& c);
ue_wrap::script_gate::Verdict OnActionPre(const ue_wrap::script_gate::Call& c);
void OnActionPost(const ue_wrap::script_gate::Call& c);
void ResetClientObjects();

// ---- printer_job_host.cpp -------------------------------------------------------------------------------------

void OnPrintPost(const ue_wrap::script_gate::Call& c);
void OnTickPost(const ue_wrap::script_gate::Call& c);
void OnFromPrinterPost(const ue_wrap::script_gate::Call& c);
// The FinishSpawningActor Func patch's callback: a printed object the printer's tick finished spawning.
void OnFinishSpawn(void* context, void* sourceObject, void* spawnedResult);
// A printer's actor ended its play: its job ends, and every peer is told it ended with no object.
void OnPrinterEnd(const coop::element::death_seam::ActorEnd& end);
// HOST: every running job, to a joiner, with the live state as its resume fields.
void SendJobs(int slot);
void ResetHostJobs();

// ---- printer_job_client.cpp -----------------------------------------------------------------------------------

ue_wrap::script_gate::Verdict OnSelectPre(const ue_wrap::script_gate::Call& c);
ue_wrap::script_gate::Verdict OnPrintPre(const ue_wrap::script_gate::Call& c);
ue_wrap::script_gate::Verdict OnFinishPre(const ue_wrap::script_gate::Call& c);
ue_wrap::script_gate::Verdict OnTickPre(const ue_wrap::script_gate::Call& c);
// CLIENT: a printed object has been bound here: a printer's mirror waiting for it ends.
void NoteProductBound(uint32_t eid);
// CLIENT: the mirrors' interpolation and the sound, per pump tick.
void ClientJobTick();
void ResetClientJobs();

}  // namespace coop::printer_sync::detail
