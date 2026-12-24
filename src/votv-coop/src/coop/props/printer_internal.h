// coop/props/printer_internal.h (the src tree, private) -- what the 3D printer lane's files share: printer_sync (install,
// tick, the watches), printed_object_host, printed_object_client, printed_object_build and printed_object_swap (the
// printed objects), printer_job_host and printer_job_client (the print itself). What belongs to no one of them is defined
// in printer_internal.cpp. Nothing outside coop/props includes it.

#pragma once

#include "coop/element/death_seam.h"
#include "coop/element/element.h"
#include "coop/net/protocol.h"
#include "coop/printer_model/printer_model.h"
#include "coop/props/printer_models.h"
#include "ue_wrap/core/field_io.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/core/types.h"

#include <cstdint>
#include <cstring>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace coop::net { class Session; }

namespace coop::printer_sync::detail {

constexpr float kReachCm = 800.f;
constexpr float kMovedCm = 2.f, kTurnedDeg = 3.f;
// The period of a running job's samples: the host takes one this often and a mirror eases over this long, so a mirror needs
// no estimate of its own (MTA gives its interpolator the stream's known period: CNetAPI.h:24, CUnoccupiedVehicleSync.cpp:19).
constexpr double kSampleMs = 100.0;

// This lane's own calls of the watched functions, which its gates let run. (Not the gate's fromOurCode: any other mod
// call, a probe's press included, is judged as the game's.)
inline bool g_ours = false;
struct Ours {
    bool was;
    Ours() : was(g_ours) { g_ours = true; }
    ~Ours() { g_ours = was; }
};

// The session while it runs, and the role this process holds in it. A host's job and object records and a client's park
// stand or fall with the session, not with a peer being connected at the moment: a spell with no peer ends a job and a
// death the same as one with a peer.
void SetSession(coop::net::Session* session);
coop::net::Session* Running();
bool IsHost();
bool IsClient();
// The session when it runs and a peer is connected: the one a message or a stream sample is sent through.
coop::net::Session* Live();

// A model's identity as the host takes it, from the folder as it is at the first call that finds a peer connected; with no
// peer nothing is read, and a folder that gave none is read again at the next call. A job keeps it from its printer's
// selection, and its printed object copies it.
struct TakenHash {
    uint64_t value = 0;  // 0 while not taken
    uint64_t With(const std::wstring& name) {
        if (!value && Live()) value = coop::printer_models::ModelHash(name);
        return value;
    }
    // The hash for a message that goes to a guest: coop/printer_model is told, and makes the model's file for those who
    // lack it. A model that is only selected on a printer is not carried.
    uint64_t Carried(const std::wstring& name) {
        if (With(name) && Live()) coop::printer_model::Want(value, name, coop::printer_models::ModelDir(name));
        return value;
    }
};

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
// HOST: selects and prints for somebody who is not at this machine's printer screen, with the model's own settings. Whether
// the choice ran; `ran` whether the print did.
bool PrintUnattended(void* printer, const std::wstring& name, bool* ran);

template <size_t M>
uint8_t PutText(char (&dst)[M], const std::string& s) {
    const size_t n = s.size() < M ? s.size() : M;
    std::memcpy(dst, s.data(), n);
    return static_cast<uint8_t>(n);
}
std::wstring TextOf(const char* s, uint8_t len, size_t max);

// A float of centimetres as the wire's whole centimetres, clamped.
int16_t Cm16(float v);

// Whether the puppet of `slot` stands within kReachCm of `actor`.
bool InReach(int slot, void* actor);

// ---- printed_object_host.cpp ----------------------------------------------------------------------------------

// HOST: where each printed object rests, one object read per pump tick, round-robin, none twice within 500 ms.
void HostObjectsTick();
// HOST: a printed object the game's own load has built is tracked; a body that ran on one may have changed its light or
// bites; one ended its play.
void NoteLoaded(void* actor);
void NoteChanged(void* actor);
void OnPrintedEnd(const coop::element::death_seam::ActorEnd& end);
// HOST: a printed object the printer's tick has just finished spawning: its element exists from here, so the eid is known
// before its model loads. Nothing is sent.
void MintProduct(void* product);
// HOST: the product's model is loaded (the printer's own loadFromPrinter): its state is sent to every peer, with its
// job's hash. The eid, or kInvalidId.
coop::element::ElementId AnnounceProduct(void* product, const TakenHash& job);
// HOST: every tracked printed object, to a joiner.
void SendObjects(int slot);
void ResetHostObjects();

// ---- printed_object_client.cpp --------------------------------------------------------------------------------

ue_wrap::script_gate::Verdict OnLoadPre(const ue_wrap::script_gate::Call& c);
void OnLoadPost(const ue_wrap::script_gate::Call& c);
ue_wrap::script_gate::Verdict OnActionPre(const ue_wrap::script_gate::Call& c);
void OnActionPost(const ue_wrap::script_gate::Call& c);
void ResetClientObjects();

// ---- printed_object_build.cpp ---------------------------------------------------------------------------------

// CLIENT: a copy of the host's object, spawned deferred with its name and key written and finished. Nothing is loaded.
void* SpawnCopy(const coop::net::PrintedStatePayload& p, const std::wstring& key, const std::wstring& name);
// A box of the host's bounds on `proceduralMesh` (a printer's or a printed object's): the model of a player whose folder
// is not the host's. Section 0, with its own instance of the print material set to `colour` and fully revealed (the
// caller drives `alpha` of a printing mesh), and `collision` its convex hull. `mid` receives that instance, or null when
// the material did not load. False when nothing was built: the red arm printer_standin_off builds none, and a mesh with
// no bounds has nothing to box. Each half axis is built at least 1 cm (a thin print's rounds to 0).
bool BuildStandIn(void* proceduralMesh, const ue_wrap::FVector& centre, const ue_wrap::FVector& half, bool collision,
                  const ue_wrap::FLinearColor& colour, void** mid);

// ---- printed_object_swap.cpp ----------------------------------------------------------------------------------

// What a client shows of a model: its own folder's, the host's file written out, or a box.
enum class Shown : uint8_t { Box, Own, Host };
struct Want {
    Shown shown = Shown::Box;
    std::filesystem::path root;  // Shown::Host: the asset folder to load from
};
// CLIENT: what the model `name` of `hash` is to be shown as now.
Want WantOf(uint64_t hash, const std::wstring& name);
// CLIENT: runs `build`, the game's load of the model `name`, as `want` (Own or Host) says, the host's file with its
// folder as the asset folder. `build` answers whether the model stands. Null when it does, else why not: past the
// session's texture pixels, or nothing built; that model is then not tried again this session.
const char* LoadShown(uint64_t hash, const std::wstring& name, const Want& want, const std::function<bool()>& build);
// CLIENT: a copy bound to its element: it shows its model at once when that stands written, else a box of the host's
// bounds, and is kept for later changes. The actor that shows it (another one when a failed load took this one), or
// null when none could be made.
void* ShowCopy(void* actor, const coop::net::PrintedStatePayload& p, const std::wstring& name);
// CLIENT: the host's later state of a copy, which one made anew is built from.
void KeepCopyState(const coop::net::PrintedStatePayload& p, const std::wstring& name);
// CLIENT: the host's object is gone.
void ForgetCopy(uint32_t eid);
// CLIENT: the model `name` of `hash` is named, or its standing moved: logged, and its copies are looked at again.
void NoteStanding(uint64_t hash, const std::wstring& name);
// CLIENT: the copies whose standing moved are changed, per pump tick. `mirror` rebuilds one due mirror of a running job and
// says whether it did, ahead of every copy and at the same pace; null when none is due.
void CopiesTick(bool (*mirror)());
void ResetCopies();

// ---- printer_job_host.cpp -------------------------------------------------------------------------------------

void OnSelectPost(const ue_wrap::script_gate::Call& c);
void OnPrintPost(const ue_wrap::script_gate::Call& c);
void OnTickPost(const ue_wrap::script_gate::Call& c);
void OnFromPrinterPost(const ue_wrap::script_gate::Call& c);
// The FinishSpawningActor Func patch's callback: a printed object the printer's tick finished spawning.
void OnFinishSpawn(void* context, void* sourceObject, void* spawnedResult);
// Whether any job runs on this host: the FinishSpawningActor patch is armed while one does.
bool HostJobsRunning();
// Installs that patch, armed only when a job already runs: asked each tick until GameplayStatics resolves, a bounded number of times.
void EnsureFinishHook();
// Arms or disarms the FinishSpawningActor patch.
void ArmFinishHook(bool on);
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
// CLIENT: the host's PrintedState for printed object `eid` is settled here, bound or refused. A printer's mirror that waits
// for it ends; otherwise the outcome is kept for the job end that names the object.
void NoteProductSettled(uint32_t eid, bool bound);
// CLIENT: the mirrors' interpolation and the sound, per pump tick.
void ClientJobTick();
// CLIENT: the standing of the model `name` of `hash` may have moved: its mirrors are to be looked at again.
void MarkMirrors(uint64_t hash, const std::wstring& name);
// CLIENT: whether a mirror is to be looked at again, and the rebuild of one whose standing moved. False when none did.
bool MirrorsDue();
bool RebuildDueMirror();
void ResetClientJobs();

}  // namespace coop::printer_sync::detail
