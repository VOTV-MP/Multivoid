// coop/props/printer_sync.cpp -- a 3D print and the object it prints, the host's. See the header.

#include "coop/props/printer_sync.h"

#include "coop/element/identity_create.h"
#include "coop/element/registry.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/permissions/gameplay_nodes.h"
#include "coop/permissions/permission_host.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/player/roster_ledger.h"
#include "coop/text/utf8_codec.h"
#include "l10n/l10n.h"
#include "coop/props/prop_element_tracker.h"
#include "coop/props/printer_models.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/field_io.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/fstring_utils.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_attach.h"
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/engine/engine_pawn.h"
#include "ue_wrap/facts/function_row.h"
#include "ue_wrap/world/votv_lib.h"

#include <windows.h>

#include <atomic>
#include <cmath>
#include <cstring>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace coop::printer_sync {
namespace {

namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace N  = coop::net;
namespace OI = ue_wrap::object_index;
namespace PM = coop::printer_models;
namespace PT = coop::prop_element_tracker;
namespace sg = ue_wrap::script_gate;
using coop::element::ElementId;
using ue_wrap::FRotator;
using ue_wrap::FVector;

std::atomic<N::Session*> g_session{nullptr};

UE_FACT_FN(kRowPrint, "printer_sync", L"3dPrinterAnim_C", L"print", Declared);
UE_FACT_FN(kRowSelect, "printer_sync", L"3dPrinterAnim_C", L"selectMesh", Declared);
UE_FACT_FN(kRowAction, "printer_sync", L"printedObject_C", L"actionOptionIndex", Declared);
UE_FACT_FN(kRowLoad, "printer_sync", L"printedObject_C", L"load", Declared);
constexpr int kTag = 0x50520001;  // 'PR' 1

constexpr uint64_t kScanMs = 250;      // the host's walk of the printed objects
constexpr uint64_t kRestReadMs = 500;  // and of where each rests
constexpr float kReachCm = 800.f;
constexpr float kMovedCm = 2.f, kTurnedDeg = 3.f;
constexpr uint8_t kActionEat = 4, kActionLight = 5;

uint64_t Now() { return ::GetTickCount64(); }

// This lane's own calls of the watched functions, which its gates let run. (Not the gate's fromOurCode: any other mod
// call, a probe's press included, is judged as the game's.)
bool g_ours = false;
struct Ours {
    bool was;
    Ours() : was(g_ours) { g_ours = true; }
    ~Ours() { g_ours = was; }
};

N::Session* Live() {
    N::Session* s = g_session.load(std::memory_order_acquire);
    return (s && s->running() && s->connected()) ? s : nullptr;
}
bool IsHost() { N::Session* s = Live(); return s && s->role() == N::Role::Host; }
bool IsClient() { N::Session* s = Live(); return s && s->role() == N::Role::Client; }

void* g_printedClass = nullptr;
void* PrintedClass() {
    if (!g_printedClass) g_printedClass = OI::ClassByName(L"printedObject_C");
    return g_printedClass;
}

std::vector<void*> AllPrinted() {
    std::vector<void*> out;
    if (void* const c = PrintedClass())
        OI::ForEachInstance(c, [](void* ctx, void* obj, int32_t) {
            if (obj && R::IsLive(obj) && !R::NameStartsWith(R::NameOf(obj), L"Default__"))
                static_cast<std::vector<void*>*>(ctx)->push_back(obj);
        }, &out);
    return out;
}

int32_t Off(void* obj, const wchar_t* name) { return obj ? R::FindPropertyOffset(R::ClassOf(obj), name) : -1; }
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
std::wstring Str(void* obj, const wchar_t* name) {
    const int32_t o = Off(obj, name);
    return o >= 0 ? ue_wrap::field_io::ReadFStringAt(obj, o) : std::wstring();
}
std::wstring KeyOf(void* obj) {
    const R::FName k = Get<R::FName>(obj, L"key", R::FName{0, 0});
    if (k.ComparisonIndex == 0) return {};
    std::wstring s = R::ToString(k);
    return s == L"None" ? std::wstring() : s;
}

bool CallNoArgs(void* obj, const wchar_t* fn) {
    void* const f = obj ? R::FindDispatchFunctionCached(R::ClassOf(obj), fn) : nullptr;
    ue_wrap::ParamFrame frame(f);
    return f && frame.valid() && ue_wrap::Call(obj, frame);
}

ElementId EidOf(void* actor) { return actor ? coop::element::Registry::Get().EidForActor(actor) : coop::element::kInvalidId; }
void* ActorOf(uint32_t eid) {
    coop::element::Element* el = coop::element::Registry::Get().Get(static_cast<ElementId>(eid));
    void* const a = el ? el->GetActor() : nullptr;
    return (a && R::IsLiveByIndex(a, el->GetInternalIdx())) ? a : nullptr;
}

template <size_t M>
uint8_t PutText(char (&dst)[M], const std::string& s) {
    const size_t n = s.size() < M ? s.size() : M;
    std::memcpy(dst, s.data(), n);
    return static_cast<uint8_t>(n);
}
std::wstring TextOf(const char* s, uint8_t len, size_t max) { return PM::FromUtf8(s, len <= max ? len : max); }

bool InReach(int slot, void* actor) {
    coop::RemotePlayer* rp = coop::players::Registry::Get().Puppet(static_cast<uint8_t>(slot));
    FVector p{}, a{};
    if (!rp || !rp->valid() || !rp->TryGetLocation(p) || !E::TryGetActorLocation(actor, a)) return false;
    const float x = p.X - a.X, y = p.Y - a.Y, z = p.Z - a.Z;
    return x * x + y * y + z * z <= kReachCm * kReachCm;
}

// ---- the host: printed objects -------------------------------------------------------------------

struct Tracked {
    void* actor = nullptr;
    int32_t idx = -1;
    std::wstring key, name;
    uint64_t hash = 0;
    FVector loc{};
    FRotator rot{};
    uint8_t light = 0;
    int32_t bites = 0;
};
std::unordered_map<uint32_t, Tracked> g_tracked;  // host, by element id
uint64_t g_scanAt = 0, g_restAt = 0, g_printsRun = 0;

bool MakeState(uint32_t eid, Tracked& t, N::PrintedStatePayload& p) {
    p = N::PrintedStatePayload{};
    p.eid = eid;
    p.op = N::kPrintedBorn;
    p.light = t.light;
    p.bites = t.bites;
    p.hash = t.hash;
    p.loc[0] = t.loc.X; p.loc[1] = t.loc.Y; p.loc[2] = t.loc.Z;
    p.rot[0] = t.rot.Pitch; p.rot[1] = t.rot.Yaw; p.rot[2] = t.rot.Roll;
    p.keyLen = PutText(p.key, PM::ToUtf8(t.key));
    p.nameLen = PutText(p.name, PM::ToUtf8(t.name));
    return true;
}

void SendState(int slot, uint32_t eid, Tracked& t) {
    N::Session* s = Live();
    if (!s) return;
    N::PrintedStatePayload p{};
    MakeState(eid, t, p);
    if (slot < 0) s->SendReliable(N::ReliableKind::PrintedState, &p, sizeof(p));
    else s->SendReliableToSlot(slot, N::ReliableKind::PrintedState, &p, sizeof(p));
}

void ReadPose(Tracked& t) {
    E::TryGetActorLocation(t.actor, t.loc);
    E::TryGetActorRotation(t.actor, t.rot);
}

void Enroll(void* actor) {
    const std::wstring name = Str(actor, L"name");
    if (name.empty()) return;  // its print has not handed it its model yet
    // GetKey mints the save key (lib_C's assignKey) as the game's own save would.
    std::wstring key;
    if (void* const fn = R::FindDispatchFunctionCached(R::ClassOf(actor), L"GetKey")) {
        ue_wrap::ParamFrame f(fn);
        if (f.valid() && ue_wrap::Call(actor, f)) {
            const R::FName k = f.Get<R::FName>(L"key");
            if (k.ComparisonIndex) key = R::ToString(k);
        }
    }
    // A host element it already holds (a session before this one) is kept.
    ElementId eid = EidOf(actor);
    if (eid == coop::element::kInvalidId) {
        PT::MarkPropElement(actor, L"", R::ClassNameOf(actor), PT::EnrollSource::kExpressSeam);
        eid = PT::GetPropElementIdForActor(actor);
    }
    if (eid == coop::element::kInvalidId) {
        UE_LOGW("printer_sync: no element for printed '%ls' -- it stays the host's alone", name.c_str());
        return;
    }
    Tracked t;
    t.actor = actor;
    t.idx = R::InternalIndexOf(actor);
    t.key = key;
    t.name = name;
    t.hash = PM::ModelHash(name);
    t.light = Get<uint8_t>(actor, L"lightActive", 0);
    t.bites = Get<int32_t>(actor, L"bites", 0);
    ReadPose(t);
    auto& slot = g_tracked[static_cast<uint32_t>(eid)] = t;
    UE_LOGI("printer_sync: printed '%ls' key '%ls' is eid=%u (hash %016llx), sent to every peer", name.c_str(),
            key.c_str(), static_cast<unsigned>(eid), static_cast<unsigned long long>(t.hash));
    SendState(-1, static_cast<uint32_t>(eid), slot);
}

void HostTick() {
    const uint64_t now = Now();
    if (now >= g_scanAt) {
        g_scanAt = now + kScanMs;
        for (void* a : AllPrinted()) {
            const ElementId e = EidOf(a);
            if (e == coop::element::kInvalidId || !g_tracked.count(static_cast<uint32_t>(e))) Enroll(a);
        }
        for (auto it = g_tracked.begin(); it != g_tracked.end();) {
            if (R::IsLiveByIndex(it->second.actor, it->second.idx)) { ++it; continue; }
            N::PrintedStatePayload p{};
            p.eid = it->first;
            p.op = N::kPrintedGone;
            if (N::Session* s = Live()) s->SendReliable(N::ReliableKind::PrintedState, &p, sizeof(p));
            UE_LOGI("printer_sync: printed eid=%u is gone on the host", it->first);
            it = g_tracked.erase(it);
        }
    }
    if (now < g_restAt) return;
    g_restAt = now + kRestReadMs;
    for (auto& [eid, t] : g_tracked) {
        const uint8_t light = Get<uint8_t>(t.actor, L"lightActive", 0);
        const int32_t bites = Get<int32_t>(t.actor, L"bites", 0);
        bool changed = light != t.light || bites != t.bites;
        t.light = light;
        t.bites = bites;
        // Where it rests: sent once it is at rest and moved, since each peer's own physics carries it in between
        // (and the held-prop stream while a player holds it).
        FVector at{};
        FRotator rot{};
        if (E::TryGetActorLocation(t.actor, at) && E::TryGetActorRotation(t.actor, rot) &&
            E::IsActorRootSimulatingPhysics(t.actor) && E::IsActorRootBodyAtRest(t.actor)) {
            const float dx = at.X - t.loc.X, dy = at.Y - t.loc.Y, dz = at.Z - t.loc.Z;
            const float turn = std::fabs(ue_wrap::NormalizeAxis(rot.Pitch - t.rot.Pitch)) +
                               std::fabs(ue_wrap::NormalizeAxis(rot.Yaw - t.rot.Yaw)) +
                               std::fabs(ue_wrap::NormalizeAxis(rot.Roll - t.rot.Roll));
            if (dx * dx + dy * dy + dz * dz > kMovedCm * kMovedCm || turn > kTurnedDeg) {
                t.loc = at;
                t.rot = rot;
                changed = true;
            }
        }
        if (changed) SendState(-1, eid, t);
    }
}

// ---- the client ----------------------------------------------------------------------------------

uint64_t g_spawned = 0, g_adopted = 0, g_unbuilt = 0;


void* FindByKey(const std::wstring& key) {
    if (key.empty()) return nullptr;
    for (void* a : AllPrinted())
        if (EidOf(a) == coop::element::kInvalidId && KeyOf(a) == key) return a;
    return nullptr;
}

void* SpawnCopy(const N::PrintedStatePayload& p, const std::wstring& key, const std::wstring& name) {
    void* const cls = PrintedClass();
    if (!cls) return nullptr;
    const FVector at{p.loc[0], p.loc[1], p.loc[2]};
    const FRotator rot{p.rot[0], p.rot[1], p.rot[2]};
    void* const a = E::BeginDeferredSpawn(cls, at, rot);
    if (!a) return nullptr;
    const int32_t nameOff = Off(a, L"name");
    if (nameOff >= 0) ue_wrap::field_io::WriteFStringField(a, nameOff, name);
    if (!key.empty()) Put<R::FName>(a, L"key", ue_wrap::fname_utils::StringToFName(key));
    if (!E::FinishDeferredSpawn(a, at, rot)) return nullptr;
    return a;
}

void ApplyState(const N::PrintedStatePayload& p) {
    const std::wstring key = TextOf(p.key, p.keyLen, N::kPrintKeyMax);
    const std::wstring name = TextOf(p.name, p.nameLen, N::kPrintNameMax);
    void* actor = ActorOf(p.eid);
    bool fresh = false;
    if (!actor) {
        if ((actor = FindByKey(key))) {
            ++g_adopted;
        } else if ((actor = SpawnCopy(p, key, name))) {
            ++g_spawned;
            fresh = true;
        } else {
            UE_LOGW("printer_sync: could not make printed eid=%u ('%ls')", p.eid, name.c_str());
            return;
        }
        coop::element::CreateOrAdoptPropMirror(static_cast<ElementId>(p.eid), actor, L"", R::ClassNameOf(actor), 0,
                                               false);
        const uint64_t mine = PM::ModelHash(name);
        const bool same = mine && mine == p.hash;
        if (same) {
            if (!Get<uint8_t>(actor, L"loaded", 0)) {
                void* const fn = R::FindDispatchFunctionCached(R::ClassOf(actor), L"load");
                ue_wrap::ParamFrame f(fn);
                if (fn && f.valid()) { Ours ours; ue_wrap::Call(actor, f); }  // configInfo false: no printer widget is read
            }
        } else {
            ++g_unbuilt;  // this player's file is not the host's: the object is left as spawned, with no model
        }
        UE_LOGI("printer_sync: printed eid=%u '%ls' key '%ls' %s here, %s (mine %016llx, host %016llx)", p.eid,
                name.c_str(), key.c_str(), fresh ? "spawned" : "adopted",
                same ? "built from this player's file" : "left unbuilt", static_cast<unsigned long long>(mine),
                static_cast<unsigned long long>(p.hash));
    }
    if (!R::IsLive(actor)) return;
    Put<int32_t>(actor, L"bites", p.bites);
    if (Get<uint8_t>(actor, L"lightActive", 0) != p.light) {
        Put<uint8_t>(actor, L"lightActive", p.light);
        CallNoArgs(actor, L"updLight");
    }
    // Where the host's copy rests, unless this player holds this one.
    if (fresh) return;
    void* const me = coop::players::Registry::Get().Local();
    if (me && E::IsMainPlayerGrabbing(me, actor)) return;
    FVector at{};
    FRotator rot{};
    if (!E::TryGetActorLocation(actor, at) || !E::TryGetActorRotation(actor, rot)) return;
    const FVector to{p.loc[0], p.loc[1], p.loc[2]};
    const FRotator tr{p.rot[0], p.rot[1], p.rot[2]};
    const float dx = at.X - to.X, dy = at.Y - to.Y, dz = at.Z - to.Z;
    const float turn = std::fabs(ue_wrap::NormalizeAxis(rot.Pitch - tr.Pitch)) +
                       std::fabs(ue_wrap::NormalizeAxis(rot.Yaw - tr.Yaw)) +
                       std::fabs(ue_wrap::NormalizeAxis(rot.Roll - tr.Roll));
    if (dx * dx + dy * dy + dz * dz <= kMovedCm * kMovedCm && turn <= kTurnedDeg) return;
    E::SetActorLocation(actor, to);
    E::SetActorRotation(actor, tr);
    E::SetActorRootPhysicsVelocity(actor, FVector{}, FVector{});
}

// The game's load of a printed object, from the save a joiner loaded: without the model here it would destroy the object
// ("Error loading a model"), so it is cancelled until the host's state names it.
sg::Verdict OnLoadPre(const sg::Call& c) {
    if (!IsClient() || !c.object || g_ours) return sg::Verdict::Run;
    if (PM::ModelHash(Str(c.object, L"name"))) return sg::Verdict::Run;
    UE_LOGI("printer_sync: a loaded printed object's model '%ls' is not on this machine -- its load is cancelled",
            Str(c.object, L"name").c_str());
    return sg::Verdict::Cancel;
}

// A client's E-menu on a printed object: its light is asked of the host; its bite is its own player's, told to the host.
std::unordered_map<void*, int32_t> g_bitesBefore;
sg::Verdict OnActionPre(const sg::Call& c) {
    if (!IsClient() || !c.object || g_ours) return sg::Verdict::Run;
    const int32_t off = c.locals ? R::FindParamOffset(c.function, L"action") : -1;
    if (off < 0) return sg::Verdict::Run;
    const uint8_t action = c.locals[off];
    const ElementId eid = EidOf(c.object);
    if (eid == coop::element::kInvalidId) return sg::Verdict::Run;
    if (action == kActionLight) {
        N::PrintedIntentPayload p{};
        p.eid = static_cast<uint32_t>(eid);
        p.op = N::kPrintedLight;
        if (N::Session* s = Live()) s->SendReliable(N::ReliableKind::PrintedIntent, &p, sizeof(p));
        return sg::Verdict::Cancel;
    }
    if (action == kActionEat) g_bitesBefore[c.object] = Get<int32_t>(c.object, L"bites", 0);
    return sg::Verdict::Run;
}
void OnActionPost(const sg::Call& c) {
    auto it = c.object ? g_bitesBefore.find(c.object) : g_bitesBefore.end();
    if (it == g_bitesBefore.end()) return;
    const int32_t before = it->second;
    g_bitesBefore.erase(it);
    const ElementId eid = EidOf(c.object);
    const bool bitten = !R::IsLive(c.object) || Get<int32_t>(c.object, L"bites", before) < before;
    if (!bitten || eid == coop::element::kInvalidId) return;
    N::PrintedIntentPayload p{};
    p.eid = static_cast<uint32_t>(eid);
    p.op = N::kPrintedBite;
    if (N::Session* s = Live()) s->SendReliable(N::ReliableKind::PrintedIntent, &p, sizeof(p));
}

// ---- a client's press -----------------------------------------------------------------------------
//
// E opens the printer's own screen on a client, listing this player's folder. A click on a model is the game's
// selectMesh and its print button the game's print: neither runs on this copy. The model is remembered at the first and
// asked of the host at the second, which answers every ask once (PrintReply) and shows its words as the game's hint.

std::unordered_map<uint32_t, std::wstring> g_picked;  // client: a printer's element id -> the model its player chose last
bool g_askOut = false;                                // client: one ask awaits the host's reply
uint64_t g_asksSent = 0, g_repliesHeard = 0;

constexpr uint8_t kHintNotify = 0, kHintRefusal = 1;  // enum_notifyType, as the kerfur commands' refusals use it

const char* ReplyLine(uint8_t reason) {
    switch (reason) {
    case N::kPrintReplyPrinting:        return l10n::T("The host is printing your model.");
    case N::kPrintReplyNodeRefused:     return l10n::T("The host has not allowed you to use the printer");
    case N::kPrintReplyHostLacksModel:  return l10n::T("The host does not have that model.");
    case N::kPrintReplyBusy:            return l10n::T("Your last print is still running.");
    case N::kPrintReplyOutOfReach:      return l10n::T("You are too far from the printer.");
    case N::kPrintReplyPrinterActive:   return l10n::T("The printer is already printing.");
    case N::kPrintReplyNoModel:         return l10n::T("That is not a model the host can print.");
    case N::kPrintReplyNoPrinter:       return l10n::T("The host does not know that printer.");
    }
    return nullptr;
}

bool ShowHint(uint8_t reason) {
    const char* const line = ReplyLine(reason);
    void* const local = coop::players::Registry::Get().Local();
    std::wstring text;
    return line && local && coop::text::FromUtf8Strict(line, std::strlen(line), &text) &&
           ue_wrap::votv_lib::AddHint(text, reason == N::kPrintReplyPrinting ? kHintNotify : kHintRefusal, local);
}

// selectMesh on a client: the model is remembered for the printer and the call cancelled.
sg::Verdict OnSelectPre(const sg::Call& c) {
    if (!IsClient() || !c.object || g_ours) return sg::Verdict::Run;
    const ElementId eid = EidOf(c.object);
    if (eid == coop::element::kInvalidId) return sg::Verdict::Run;  // a printer the host does not know is this peer's
    const int32_t off = c.locals ? R::FindParamOffset(c.function, L"meshName") : -1;
    if (off < 0) {
        UE_LOGW("printer_sync: selectMesh has no meshName parameter here -- this client's choice is not remembered");
        return sg::Verdict::Run;
    }
    g_picked[static_cast<uint32_t>(eid)] = ue_wrap::field_io::ReadFStringAt(c.locals, off);
    return sg::Verdict::Cancel;
}

// print on a client: asked of the host with the remembered model, and cancelled on this copy. No model remembered (the
// game's own print one second after begin play, or a click on the button with nothing chosen) asks nothing.
sg::Verdict OnPrintPre(const sg::Call& c) {
    if (!IsClient() || !c.object || g_ours) return sg::Verdict::Run;
    const ElementId eid = EidOf(c.object);
    if (eid == coop::element::kInvalidId) return sg::Verdict::Run;  // a printer the host does not know is this peer's
    const auto it = g_picked.find(static_cast<uint32_t>(eid));
    if (it == g_picked.end() || it->second.empty()) return sg::Verdict::Cancel;
    if (g_askOut) {
        ShowHint(N::kPrintReplyBusy);
        return sg::Verdict::Cancel;
    }
    N::PrintAskPayload p{};
    p.printerEid = static_cast<uint32_t>(eid);
    p.nameLen = PutText(p.name, PM::ToUtf8(it->second));
    N::Session* const s = Live();
    if (s && s->SendReliable(N::ReliableKind::PrintAsk, &p, sizeof(p))) {
        g_askOut = true;
        ++g_asksSent;
        UE_LOGI("printer_sync: this client's print of '%ls' on eid=%u asked of the host", it->second.c_str(), p.printerEid);
    } else {
        UE_LOGW("printer_sync: this client's print of '%ls' on eid=%u could not be sent", it->second.c_str(), p.printerEid);
    }
    return sg::Verdict::Cancel;
}

bool g_watchesRegistered = false, g_watchesSettled = false;
void SettleWatches() {
    if (g_watchesSettled) return;
    if (!g_watchesRegistered) {
        g_watchesRegistered = true;
        const bool a = sg::WatchName(kRowPrint, kTag, &OnPrintPre, nullptr);
        const bool s = sg::WatchName(kRowSelect, kTag, &OnSelectPre, nullptr);
        const bool b = sg::WatchName(kRowAction, kTag, &OnActionPre, &OnActionPost);
        const bool c = sg::WatchName(kRowLoad, kTag, &OnLoadPre, nullptr);
        if (!a || !s || !b || !c) {
            g_watchesSettled = true;
            UE_LOGE("printer_sync: the gate took no watch (print %d, select %d, action %d, load %d) -- a print stays "
                    "its machine's", a, s, b, c);
            return;
        }
    }
    sg::ResolvePendingNames();
    if (!sg::NameWatchSettled(kRowPrint, kTag) || !sg::NameWatchSettled(kRowSelect, kTag) ||
        !sg::NameWatchSettled(kRowAction, kTag) || !sg::NameWatchSettled(kRowLoad, kTag))
        return;
    g_watchesSettled = true;
    UE_LOGI("printer_sync: watches settled (print live=%d, select live=%d, action live=%d, load live=%d)",
            sg::NameWatchLive(kRowPrint, kTag) ? 1 : 0, sg::NameWatchLive(kRowSelect, kTag) ? 1 : 0,
            sg::NameWatchLive(kRowAction, kTag) ? 1 : 0, sg::NameWatchLive(kRowLoad, kTag) ? 1 : 0);
}

// ---- the host's judgment of an ask --------------------------------------------------------------------

struct Job {  // host: the printer one slot's ask started
    void* printer = nullptr;
    int32_t idx = -1;
};
Job g_jobOf[coop::net::kMaxPeers];

void Reply(int slot, uint32_t eid, uint8_t reason) {
    N::PrintReplyPayload r{};
    r.printerEid = eid;
    r.reason = reason;
    N::Session* const s = Live();
    if (s) s->SendReliableToSlot(slot, N::ReliableKind::PrintReply, &r, sizeof(r));
    UE_LOGI("printer_sync: slot %d's print on eid=%u answered %u", slot, eid, static_cast<unsigned>(reason));
}

}  // namespace

void Install(coop::net::Session* session) { g_session.store(session, std::memory_order_release); }

void Tick() {
    N::Session* s = Live();
    if (!s) return;
    SettleWatches();
    if (s->role() == N::Role::Host) HostTick();
}

// The ask, judged in this order: the sender's right (the node, default granted), the printer, the name, the sender's
// reach, the sender's job still running, the printer's own, and the host's folder. The host prints what it holds.
void OnAsk(int senderSlot, const N::PrintAskPayload& p) {
    N::Session* const s = Live();
    if (!s || s->role() != N::Role::Host || senderSlot < 1 || senderSlot >= coop::net::kMaxPeers) return;
    namespace GN = coop::permissions::gameplay_nodes;
    const std::string guid = s->ProvedGuidForSlotWithToken(senderSlot, coop::roster_ledger::Get(senderSlot).bornGeneration);
    if (guid.empty() || !coop::permissions::host::Allows(guid, GN::kPrinterUse.node, GN::kPrinterUse.defaultGranted, false)) {
        Reply(senderSlot, p.printerEid, N::kPrintReplyNodeRefused);
        return;
    }
    const std::wstring name = TextOf(p.name, p.nameLen, N::kPrintNameMax);
    void* const printer = coop::element::LivePropActor(static_cast<ElementId>(p.printerEid));
    void* const cls = OI::ClassByName(L"3dPrinterAnim_C");
    if (!printer || !cls || R::ClassOf(printer) != cls) {
        Reply(senderSlot, p.printerEid, N::kPrintReplyNoPrinter);
        return;
    }
    if (!PM::IsPlainName(name)) {
        Reply(senderSlot, p.printerEid, N::kPrintReplyNoModel);
        return;
    }
    if (!InReach(senderSlot, printer)) {
        Reply(senderSlot, p.printerEid, N::kPrintReplyOutOfReach);
        return;
    }
    const Job& last = g_jobOf[senderSlot];
    if (last.printer && R::IsLiveByIndex(last.printer, last.idx) && Get<uint8_t>(last.printer, L"active", 0)) {
        Reply(senderSlot, p.printerEid, N::kPrintReplyBusy);
        return;
    }
    if (Get<uint8_t>(printer, L"active", 0)) {
        Reply(senderSlot, p.printerEid, N::kPrintReplyPrinterActive);
        return;
    }
    if (!PM::HasModel(name)) {
        Reply(senderSlot, p.printerEid, N::kPrintReplyHostLacksModel);
        return;
    }
    // The host's printer takes the model as the client's did, from the host's own file, and prints it.
    Ours ours;
    if (void* const fn = R::FindDispatchFunctionCached(R::ClassOf(printer), L"selectMesh")) {
        ue_wrap::ParamFrame f(fn);
        uint8_t buf[16] = {};
        if (f.valid() && ue_wrap::fstring_utils::MintFString(name, buf) && f.SetRaw(L"meshName", buf, sizeof(buf)))
            ue_wrap::Call(printer, f);
    }
    const bool ran = CallNoArgs(printer, L"print");
    ++g_printsRun;
    if (ran && Get<uint8_t>(printer, L"active", 0)) g_jobOf[senderSlot] = Job{printer, R::InternalIndexOf(printer)};
    UE_LOGI("printer_sync: slot %d's print of '%ls' on eid=%u (ran=%d, active=%d)", senderSlot, name.c_str(), p.printerEid,
            ran ? 1 : 0, Get<uint8_t>(printer, L"active", 0));
    Reply(senderSlot, p.printerEid, N::kPrintReplyPrinting);
}

void OnReply(const N::PrintReplyPayload& p) {
    if (!IsClient()) return;
    g_askOut = false;
    ++g_repliesHeard;
    const bool shown = ShowHint(p.reason);
    UE_LOGI("printer_sync: the host answered this client's print on eid=%u: %u (hint %s)", p.printerEid,
            static_cast<unsigned>(p.reason), shown ? "shown" : "not shown");
}

void OnState(const N::PrintedStatePayload& p) {
    if (!IsClient()) return;
    if (p.op == N::kPrintedGone) {
        if (void* const a = ActorOf(p.eid)) E::DestroyActor(a);
        return;
    }
    ApplyState(p);
}

void OnIntent(int senderSlot, const N::PrintedIntentPayload& p) {
    if (!IsHost()) return;
    auto it = g_tracked.find(p.eid);
    if (it == g_tracked.end() || !R::IsLiveByIndex(it->second.actor, it->second.idx)) return;
    Tracked& t = it->second;
    if (!InReach(senderSlot, t.actor)) return;
    if (p.op == N::kPrintedLight) {
        Put<uint8_t>(t.actor, L"lightActive", Get<uint8_t>(t.actor, L"lightActive", 0) ? 0 : 1);
        CallNoArgs(t.actor, L"updLight");
        t.light = Get<uint8_t>(t.actor, L"lightActive", 0);
        SendState(-1, p.eid, t);
    } else if (p.op == N::kPrintedBite) {
        const int32_t bites = Get<int32_t>(t.actor, L"bites", 0) - 1;
        Put<int32_t>(t.actor, L"bites", bites);
        if (bites <= 0) {
            E::DestroyActor(t.actor);  // the walk sends its end
        } else {
            t.bites = bites;
            SendState(-1, p.eid, t);
        }
    }
}

void SendJoin(int slot) {
    if (!IsHost()) return;
    int sent = 0;
    for (auto& [eid, t] : g_tracked) {
        if (!R::IsLiveByIndex(t.actor, t.idx)) continue;
        SendState(slot, eid, t);
        ++sent;
    }
    if (sent) UE_LOGI("printer_sync: %d printed object(s) sent to joiner slot %d", sent, slot);
}

void OnDisconnect() {
    UE_LOGI("printer_sync: session end (prints run %llu; asks sent %llu answered %llu; spawned %llu adopted %llu left "
            "unbuilt %llu)",
            static_cast<unsigned long long>(g_printsRun), static_cast<unsigned long long>(g_asksSent),
            static_cast<unsigned long long>(g_repliesHeard), static_cast<unsigned long long>(g_spawned),
            static_cast<unsigned long long>(g_adopted), static_cast<unsigned long long>(g_unbuilt));
    g_tracked.clear();
    g_bitesBefore.clear();
    g_picked.clear();
    g_askOut = false;
    for (Job& j : g_jobOf) j = Job{};
    g_printsRun = g_asksSent = g_repliesHeard = g_spawned = g_adopted = g_unbuilt = 0;
}

}  // namespace coop::printer_sync
