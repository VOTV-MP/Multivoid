// coop/creatures/kerfur_convert.cpp -- the kerfur conversion (NPC to prop and back) decided at its
// verb: a client's gate refuses the verb and asks the host, the host's verb converges at its return.
// The host executor lives in kerfur_convert_host.cpp, the client apply in kerfur_convert_client.cpp.
// See coop/creatures/kerfur_convert.h.

#include "coop/creatures/kerfur_convert.h"

#include "coop/creatures/kerfur_convert_client.h"  // the wire apply
#include "coop/creatures/kerfur_convert_host.h"    // the converge and the request execution
#include "coop/creatures/kerfur_entity.h"          // the resolved classes, ReleaseKerfurForEid
#include "coop/creatures/kerfur_form_assembler.h"  // HasCapturedForm
#include "coop/creatures/kerfur_inline_turn_on.h"  // the boxes whose own actionOptionIndex is the turn-on
#include "coop/element/registry.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/facts/function_row.h"

#include <atomic>
#include <cstdint>
#include <string>
#include <vector>

namespace coop::kerfur_convert {
namespace {

namespace R  = ue_wrap::reflection;
namespace sg = ue_wrap::script_gate;
namespace EL = coop::element;

std::atomic<coop::net::Session*> g_session{nullptr};
std::atomic<bool> g_installed{false};

coop::net::Session* LoadSession() {
    return g_session.load(std::memory_order_acquire);
}

// Resolved engine refs: written by Install on the game thread before the gate watches register, read-only after.
// The kerfur classes are loaded at the main menu and live for the process (coop/dev/class_lifetime_probe measures
// it), so these refs and the watches hold across a world change.
void* g_kerfurNpcClass  = nullptr;  // kerfurOmega_C (the NPC base; ~20 data-only skin subclasses)
void* g_kerfurPropClass = nullptr;  // prop_kerfurOmega_C (the prop base; skins likewise)
int32_t g_killOff          = -1;  // kerfurOmega_C::kill bool (the BP's own turn_off guard)
// The base verb declarers, whose signatures the install checks. dropKerfurProp is overridden by the
// collar variants; the host runs the most-derived declarer, looked up on the target's own class.
void* g_dropPropFnBase     = nullptr;  // kerfurOmega_C::dropKerfurProp

// This lane's gate watches on the verbs; the form assembler keeps its own on the same ones.
constexpr const wchar_t* kTurnOffVerb = L"dropKerfurProp";
constexpr const wchar_t* kTurnOnVerb  = L"spawnKerfuro";
UE_FACT_FN(kRowDropKerfurProp, "kerfur_convert", nullptr, L"dropKerfurProp", AnyClass);
UE_FACT_FN(kRowSpawnKerfuro, "kerfur_convert", nullptr, L"spawnKerfuro", AnyClass);
constexpr int kWatchTurnOff = 0x4B430001;  // 'KC' 1
constexpr int kWatchTurnOn  = 0x4B430002;
constexpr int kWatchInlineOn = 0x4B430003;  // the turn-on a box makes in its own actionOptionIndex

// ---- the verb, on a client: refused, and asked of the host ----------------------------------

// A client never converts: the host owns which form a kerfur has. The player's own press is asked of the
// host; any other call -- the gray event, the UFO dropper -- is refused without a request, the host's copy
// of that event converting the host's kerfur. `press` says which the call is: for dropKerfurProp and
// spawnKerfuro the player's press reaches them from the kerfur's own graph, or from a drill through
// ProcessEvent with no calling frame; an inline turn-on is entered by the player's graph or a remote's, so
// there the `player` it is handed tells. Game thread.
bool g_saidEventRefusal = false;
bool g_saidUnreadable = false;

void RefuseOnClient(coop::net::Session* s, const sg::Call& c, bool toProp, bool press) {
    const char* what = toProp ? "turn_off" : "turn-on";
    if (!press) {
        if (!g_saidEventRefusal) {
            g_saidEventRefusal = true;
            const std::wstring caller = c.callerObject ? R::ClassNameOf(c.callerObject) : std::wstring(L"no caller");
            UE_LOGI("kerfur_convert[client]: %s from %ls's graph refused -- the host's own copy of it converts "
                    "the host's kerfur (said once per session)", what, caller.c_str());
        }
        return;
    }
    const EL::ElementId eid = EL::Registry::Get().EidForActor(c.object);
    if (eid == EL::kInvalidId) {
        UE_LOGW("kerfur_convert[client]: %s refused on %p, which is no wire mirror -- nothing to ask the host for",
                what, c.object);
        return;
    }
    if (!s->connected()) return;
    coop::net::KerfurConvertPayload p{};
    p.elementId = static_cast<uint32_t>(eid);
    p.toProp = toProp ? 1 : 0;
    s->SendReliable(coop::net::ReliableKind::KerfurConvertRequest, &p, sizeof(p));
    UE_LOGI("kerfur_convert[client]: %s refused here and asked of the host (eid=%u); its KerfurConvert brings "
            "the new form", what, static_cast<unsigned>(eid));
}

// ---- the verb, on the host: its bracket, and the converge at its return ----------------------

// The conversions whose verb body is running, by the verb's object, so the return finds what the
// entry saw: the old form's element id (a prop form's element is drained inside the verb, at its
// destroy seam), the verb function for the gate's own scope test, and the slot whose request runs it.
// Keyed on the object rather than counted: a body that faults, or that another consumer cancels,
// skips its return, and the entry it leaves is replaced by the next verb on that object. Game thread.
struct OpenVerb {
    void*         object;
    int32_t       idx;
    void*         function;
    EL::ElementId eid;
    bool          toProp;
    int           requestSlot;
};
std::vector<OpenVerb> g_open;

// An inline body whose `action` does not read: a client cannot tell it from a turn-on, so it is refused and
// not asked; the host runs it. Said once a session.
sg::Verdict Unreadable(bool client) {
    if (!g_saidUnreadable) {
        g_saidUnreadable = true;
        if (client) {
            UE_LOGW("kerfur_convert[client]: a kerfur box's actionOptionIndex has no readable action -- refused and "
                    "not asked (said once per session)");
        } else {
            UE_LOGE("kerfur_convert: a kerfur box's actionOptionIndex has no readable action -- run unwatched, a "
                    "turn-on by it would not converge (said once per session)");
        }
    }
    return client ? sg::Verdict::Cancel : sg::Verdict::Run;
}

sg::Verdict OnVerbPre(const sg::Call& c) {
    auto* s = LoadSession();
    if (!s || !s->running()) return sg::Verdict::Run;
    const bool toProp = (c.tag == kWatchTurnOff);
    const bool client = s->role() == coop::net::Role::Client;
    bool press = !c.callerObject || c.callerObject == c.object;
    if (c.tag == kWatchInlineOn) {
        const auto call = coop::kerfur_inline_turn_on::Read(c);
        if (call.kind == coop::kerfur_inline_turn_on::Kind::OtherAction) return sg::Verdict::Run;
        if (call.kind == coop::kerfur_inline_turn_on::Kind::Unreadable) return Unreadable(client);
        press = call.ownPress;
    }
    if (client) {
        RefuseOnClient(s, c, toProp, press);
        return sg::Verdict::Cancel;
    }
    const OpenVerb entry{c.object, R::InternalIndexOf(c.object), c.function,
                         EL::Registry::Get().EidForActor(c.object), toProp,
                         coop::kerfur_convert_host::RequestSlotFor(c.object)};
    for (OpenVerb& o : g_open) {
        if (o.object == c.object) { o = entry; return sg::Verdict::Run; }
    }
    g_open.push_back(entry);
    return sg::Verdict::Run;
}

void OnVerbPost(const sg::Call& c) {
    auto* s = LoadSession();
    if (!s || s->role() != coop::net::Role::Host) return;
    // An inline body's other actions opened nothing.
    if (c.tag == kWatchInlineOn &&
        coop::kerfur_inline_turn_on::Read(c).kind != coop::kerfur_inline_turn_on::Kind::TurnOn)
        return;
    for (auto it = g_open.begin(); it != g_open.end(); ++it) {
        if (it->object != c.object) continue;
        const OpenVerb o = *it;
        g_open.erase(it);
        coop::kerfur_convert_host::ConvergeAtReturn(o.object, o.idx, o.eid, o.toProp, o.requestSlot);
        return;
    }
}

// Is `actor` the object of a conversion verb whose body is running on this thread? The entry says
// which verb; the gate's own scope says it is still running, which an entry a faulted body left
// behind is not.
bool InOwnVerb(void* actor) {
    for (const OpenVerb& o : g_open)
        if (o.object == actor) return sg::IsBodyActive(o.function);
    return false;
}

}  // namespace

void Install(coop::net::Session* session) {
    g_session.store(session, std::memory_order_release);
    coop::kerfur_convert_client::SetSession(session);  // both halves mirror the store above
    coop::kerfur_convert_host::SetSession(session);
    if (g_installed.load(std::memory_order_acquire)) return;
    // One index probe a call until both base classes are found. From then the install settles on
    // this call, whatever resolves: a Blueprint class loads with its functions, and a full table is a
    // capacity fault to fix, not a slot to wait for.
    if (!g_kerfurNpcClass)  g_kerfurNpcClass  = ue_wrap::object_index::ClassByName(L"kerfurOmega_C");
    if (!g_kerfurPropClass) g_kerfurPropClass = ue_wrap::object_index::ClassByName(L"prop_kerfurOmega_C");
    if (!g_kerfurNpcClass || !g_kerfurPropClass) return;
    g_installed.store(true, std::memory_order_release);
    // The resolved bases are shared with kerfur_entity, so its class gates answer without
    // re-resolving.
    coop::kerfur_entity::SetKerfurClasses(g_kerfurNpcClass, g_kerfurPropClass);

    if (!g_dropPropFnBase) g_dropPropFnBase = R::FindFunction(g_kerfurNpcClass, kTurnOffVerb);
    if (g_killOff < 0)     g_killOff = R::FindPropertyOffset(g_kerfurNpcClass, L"kill");

    coop::kerfur_convert_host::SetClasses(g_kerfurNpcClass, g_kerfurPropClass);

    if (!g_dropPropFnBase) {
        UE_LOGE("kerfur_convert: dropKerfurProp did not resolve -- module DISABLED (a recooked kerfur Blueprint)");
        return;
    }
    if (g_killOff < 0) {
        // Non-fatal: the guard read degrades to no guard (a murder-mode kerfur could be turned off
        // by a request; single-player denies it).
        UE_LOGW("kerfur_convert: kerfurOmega_C 'kill' offset unresolved -- BP murder-guard not replicated");
    }
    // The host hands dropKerfurProp a zeroed 16-byte frame because it takes no params; should a game
    // update add one, the module refuses to install rather than over-read the frame.
    if (!R::FunctionParams(g_dropPropFnBase).empty()) {
        UE_LOGE("kerfur_convert: verb signature changed (dropKerfurProp now takes params) -- module DISABLED (re-RE the conversion BPs)");
        return;
    }

    // The verbs themselves, at the gate: a name watch fires for a collar variant's own override as for
    // the base's. The watch settles at the call; a refused registration is a full table, logged by the gate.
    const bool off = sg::WatchName(kRowDropKerfurProp, kWatchTurnOff, &OnVerbPre, &OnVerbPost);
    const bool on  = sg::WatchName(kRowSpawnKerfuro, kWatchTurnOn, &OnVerbPre, &OnVerbPost);
    const bool inl = coop::kerfur_inline_turn_on::Watch(kWatchInlineOn, &OnVerbPre, &OnVerbPost);
    if (!off || !on || !inl) {
        UE_LOGE("kerfur_convert: the gate refused a verb watch (turn_off=%d turn-on=%d inline turn-on=%d) -- "
                "module DISABLED", off ? 1 : 0, on ? 1 : 0, inl ? 1 : 0);
        return;
    }
    // The kill offset and the request latch flip only at this success site; the disabled paths above
    // never reach it, so requests drop there (fail closed; see kerfur_convert_host.h).
    coop::kerfur_convert_host::SetVerbs(g_killOff);
    UE_LOGI("kerfur_convert: installed (killOff=%d; the conversion is decided at the verb's gate)", g_killOff);
}

bool TryCaptureKerfurPropDestroy(void* actor, coop::element::ElementId dyingEid) {
    namespace KE = coop::kerfur_entity;
    if (!actor) return false;
    auto* s = LoadSession();
    if (!s || !s->connected() || s->role() != coop::net::Role::Host) return false;
    if (!g_kerfurPropClass) return false;
    void* cls = R::ClassOf(actor);
    if (!cls || !R::IsDescendantOfAny(cls, &g_kerfurPropClass, 1)) return false;
    // Outside a conversion verb this prop form is simply gone, and so is its kerfur's record, or its id
    // is never freed and keeps answering "kerfur" after the registry recycles it. A no-op unless this
    // eid is a tracked kerfur's current form.
    if (!InOwnVerb(actor)) {
        KE::ReleaseKerfurForEid(dyingEid);
        return false;
    }
    // Inside its turn-on: the NPC spawned before this destroy, so its capture decides. Without one the
    // verb made no successor, and this is a plain death the generic relay carries; the return releases
    // the record.
    if (!coop::kerfur_form_assembler::HasCapturedForm(/*wantNpc=*/true)) return false;
    UE_LOGI("kerfur_convert: kerfur prop %p (eid=%u) dies inside its turn-on -- the generic destroy relay "
            "SUPPRESSED, the verb's return converges it", actor, static_cast<unsigned>(dyingEid));
    return true;
}

void OnDisconnect() {
    g_open.clear();  // game thread, as the gate callbacks and the destroy seam that read it
    g_saidEventRefusal = false;
    g_saidUnreadable = false;
    coop::kerfur_convert_host::OnDisconnect();
}

}  // namespace coop::kerfur_convert
