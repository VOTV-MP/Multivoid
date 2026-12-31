// coop/props/prop_act_ask.cpp -- the client's ask of the host and its pending table; see coop/props/prop_act_request.h.
//
// The watches cancel a client's verb on a shared prop at its PRE and open the one pending record; Ask sends it. What the host
// answers is prop_act_replay.cpp's.

#include "coop/props/prop_act_request.h"
#include "prop_act_request_detail.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/element/registry.h"
#include "coop/net/net_clock.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/props/prop_act_families.h"
#include "coop/props/prop_act_lines.h"
#include "coop/props/prop_save_data.h"  // ApplyParkedBeforeTake
#include "coop/props/snack_act.h"

#include "ue_wrap/actors/prop.h"
#include "ue_wrap/actors/prop_use.h"
#include "ue_wrap/core/hot_path_guard.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/hit_result.h"
#include "ue_wrap/facts/function_row.h"

#include <cstdint>
#include <cstring>
#include <optional>
#include <string>
#include <vector>

namespace coop::prop_act_request {
namespace {

namespace E  = ue_wrap::engine;
namespace PU = ue_wrap::prop_use;
namespace R  = ue_wrap::reflection;
namespace EL = coop::element;
namespace sg = ue_wrap::script_gate;
using coop::net::PropActFamily;
using coop::net::ReliableKind;
using internal::HostPre;
using internal::LinkedSession;
using internal::ReplayingTarget;
using coop::prop_act_lines::ShowNotAsked;
using coop::prop_act_lines::ShowNotReady;

coop::net::Session* g_session = nullptr;
Pending g_rec;
uint16_t g_nextId = 0;   // the last request id; 0 is never an id
std::optional<uint32_t> g_onlyAsk;   // [dev] dev::OnlyAsk: the one element a Pocket or Hold is sent for; unset as shipped

// ---- the watches ----------------------------------------------------------------------------------------------

// Every verb that takes a shared prop into a player's hands, pockets or mouth, watched at the entry of its body by
// name. A Declared row is the class's own body: prop_food_C's is reached too by the descendants that inherit it.
UE_FACT_FN(kRowPocket, "prop_act", L"mainPlayer_C",      L"putObjectInventory2", Declared);
UE_FACT_FN(kRowHold,   "prop_act", L"mainPlayer_C",      L"Hold Object",         Declared);
UE_FACT_FN(kRowFood,   "prop_act", L"prop_food_C",       L"actionOptionIndex",   Declared);
UE_FACT_FN(kRowMre,    "prop_act", L"prop_food_mre_C",   L"actionOptionIndex",   Declared);
UE_FACT_FN(kRowPills,  "prop_act", L"prop_sleeppills_C", L"actionOptionIndex",   Declared);
// The batteries' action 4 puts them into the asker's flashlight: the pills row, its replay run on the asker's machine.
UE_FACT_FN(kRowBatts,  "prop_act", L"prop_batts_C",      L"actionOptionIndex",   Declared);
UE_FACT_FN(kRowSoap,   "prop_act", L"prop_food_soap_C",  L"playerUsedOn",        Declared);
// The snack family: prop_snack_C's body is the candy, chips, milk, sushi and soda's; the beer's own body (the wine
// inherits it) calls the parent's first.
UE_FACT_FN(kRowSnack,  "prop_act", L"prop_snack_C",      L"actionOptionIndex",   Declared);
UE_FACT_FN(kRowBeer,   "prop_act", L"prop_snack_beer_C", L"actionOptionIndex",   Declared);
UE_FACT_FN(kRowKit,    "prop_act", L"prop_medkit_pack_C", L"actionOptionIndex",  Declared);
// The cooking foods that declare their own actionOptionIndex, whose action 4 makes another food and destroys this one
// without the food body's eat: a raw patty and sausage (each into the other), the burger and hotdog dough (into buns).
UE_FACT_FN(kRowPatty,   "prop_act", L"prop_cookingFood_rawPatty_C",    L"actionOptionIndex", Declared);
UE_FACT_FN(kRowSausage, "prop_act", L"prop_cookingFood_rawSausage_C",  L"actionOptionIndex", Declared);
UE_FACT_FN(kRowBurger,  "prop_act", L"prop_cookingFood_doughBurger_C", L"actionOptionIndex", Declared);
UE_FACT_FN(kRowHotdog,  "prop_act", L"prop_cookingFood_doughHotdog_C", L"actionOptionIndex", Declared);
// The cookie tray's and the bread mold bread's action 4 leaves what they hold (cookies and a tray; a bread and a mold) and
// destroys them.
UE_FACT_FN(kRowTray,  "prop_act", L"prop_cookietray_C",      L"actionOptionIndex", Declared);
UE_FACT_FN(kRowBread, "prop_act", L"prop_breadmold_bread_C", L"actionOptionIndex", Declared);
// The lantern prank's notepad: any use of it leaves a plain notebook, sends an Ariral at the door and destroys it.
// The Arirals' bomb box (a trigger_eventer gift): its action 4 spawns an explosion at its `exp` and destroys it. A client's
// blast is its own world's and the explosion lane removes it there, so the open is the host's, as a conversion is.
UE_FACT_FN(kRowBombBox, "prop_act", L"prop_bombbox_C", L"actionOptionIndex", Declared);
UE_FACT_FN(kRowBusterNote, "prop_act", L"prop_notebook_busterSpawner_C", L"actionOptionIndex", Declared);
constexpr int kTagConvert = 0x50414341;   // "PACA".."PACH", one per conversion row
constexpr int kBusterNote = static_cast<int>(kBusterNoteIndex);   // its conversion row, whatever the action
constexpr int kTagPocket = 0x50414331, kTagHold = 0x50414332, kTagFood = 0x50414333,
              kTagMre = 0x50414334, kTagPills = 0x50414335, kTagSoap = 0x50414336,
              kTagSnack = 0x50414337, kTagBeer = 0x50414338, kTagKit = 0x50414339;   // "PAC1".."PAC9"
constexpr int kTagBatts = 0x50414349;   // "PACI", past the conversion rows'

// The action index of eating, opening a food or a first aid kit, taking pills and using batteries.
constexpr uint8_t kEatAction = 4;

// The trash lanes own the trash actors; a take or use of one is theirs.
bool InTrashLane(void* actor) { return ue_wrap::prop::IsTrashActor(actor) || ue_wrap::prop::IsTrashBitsPile(actor); }

template <class T>
bool ReadParam(R::ParamOffset& offset, const sg::Call& c, T& out) {
    const int32_t o = offset.Of(c.function);
    if (o < 0 || !c.locals) return false;
    std::memcpy(&out, c.locals + o, sizeof(T));
    return true;
}

// The parameters of an actionOptionIndex body, each in the offset cache of its own function.
struct ActionParams {
    R::ParamOffset action{L"action"};
    R::ParamOffset lookAt{L"lookAtComponent"};
};
ActionParams g_foodParams, g_mreParams, g_pillsParams, g_snackParams, g_beerParams, g_kitParams, g_battsParams;
ActionParams g_convertParams[kConvertCount];

struct SoapParams {
    R::ParamOffset holdObject{L"holdObject"};
    R::ParamOffset lookAt{L"lookAtComponent"};
    R::ParamOffset holdPropName{L"holdPropName"};
};
SoapParams g_soapParams;

// prop_sponge_C, found again when a world reload has re-created it.
ue_wrap::CachedObjRef g_spongeClass;
void* SpongeClass() {
    if (!g_spongeClass.Alive()) g_spongeClass.Set(ue_wrap::object_index::ClassByName(L"prop_sponge_C"));
    return g_spongeClass.Raw();
}

// Does the call end in a destroy of its prop? Read on the client's copy. A call the prediction cannot read asks the
// host anyway: its grant or its refusal is safe either way, and a needless ask aborts.
bool IsEat(ActionParams& params, const sg::Call& c) {
    uint8_t action = 0;
    return !ReadParam(params.action, c, action) || action == kEatAction;
}

bool FoodDestroys(const sg::Call& c) {
    uint8_t action = 0;
    if (ReadParam(g_foodParams.action, c, action) && action != kEatAction) return false;
    int32_t uses = 0;
    bool notEdible = false;
    if (!PU::ReadFoodUse(c.object, uses, notEdible)) return true;
    return !notEdible && uses <= 1;
}
bool MreDestroys(const sg::Call& c) { return IsEat(g_mreParams, c); }
template <int I>
bool ConvertDestroys(const sg::Call& c) { return I == kBusterNote || IsEat(g_convertParams[I], c); }
bool KitDestroys(const sg::Call& c) { return IsEat(g_kitParams, c); }
bool PillsDestroys(const sg::Call& c) { return IsEat(g_pillsParams, c); }
// A press that ends in the game's hint instead aborts at the replay.
bool BattsDestroys(const sg::Call& c) { return IsEat(g_battsParams, c); }
// A snack is asked on every eat: a sip, an open and the last use all change the shared copy, whatever the client's copy
// predicts.
bool SnackAsks(const sg::Call& c) { return IsEat(g_snackParams, c); }
bool BeerAsks(const sg::Call& c) { return IsEat(g_beerParams, c); }

// The soap's last use on a dry sponge in the hand: the body returns unless the hand holds a sponge with no soap.
bool SoapDestroys(const sg::Call& c) {
    void* hold = nullptr;
    if (!ReadParam(g_soapParams.holdObject, c, hold)) return true;
    if (!hold) return false;
    void* const sponge = SpongeClass();
    if (!sponge) return true;
    if (!ue_wrap::prop::WalksToBase(R::ClassOf(hold), sponge)) return false;
    float spongeSoap = 0.0f;
    if (PU::ReadSpongeSoap(hold, spongeSoap) && spongeSoap > 0.0f) return false;
    int32_t soap = 0;
    return !PU::ReadSoapAmount(c.object, soap) || soap == 1;
}

enum class Gate : uint8_t { Run, Cancel, Ask };
sg::Verdict ToVerdict(Gate g) { return g == Gate::Cancel ? sg::Verdict::Cancel : sg::Verdict::Run; }

// What a client's call on `target` is: its own (Run), refused for now (Cancel), or the host's to grant (Ask, with the
// target's element id). `c.object` is the player of a pocket or hold, the prop of a use.
Gate ClientGate(const sg::Call& c, void* target, bool (*destroys)(const sg::Call&), EL::ElementId& eid) {
    if (ReplayingTarget(target)) return Gate::Run;
    if (!target || InTrashLane(target)) return Gate::Run;
    if (destroys && !destroys(c)) return Gate::Run;
    eid = EL::Registry::Get().EidForActor(target);
    const EL::Element* el = eid != EL::kInvalidId ? EL::Registry::Get().Get(eid) : nullptr;
    // The row decides, never the key: a client-born spawn is keyed and rowless and is the client's own.
    if (el && el->IsMirror() && el->GetType() == EL::ElementType::Prop) return Gate::Ask;
    // A native take of a shared prop not bound yet would duplicate it.
    if (coop::prop_act_families::NotBoundYet(target, c.object)) {
        ShowNotReady();
        return Gate::Cancel;
    }
    return Gate::Run;
}

// The hit parameter of one use function: its offset in the offset cache, its size read once per function. The
// function is held by slot and serial, as the offset cache holds it, so a freed function's size is never reused.
struct HitParam {
    R::ParamOffset offset{L"hit"};
    ue_wrap::CachedObjRef sizeFn;
    int32_t size = -1;
};
HitParam g_foodHit, g_mreHit, g_pillsHit, g_soapHit, g_snackHit, g_beerHit, g_kitHit, g_battsHit;
HitParam g_convertHit[kConvertCount];

// The hit of a use, as the replay writes it back: only its component and place matter.
void CaptureHit(const sg::Call& c, HitParam& param, Pending& p) {
    const int32_t off = param.offset.Of(c.function);
    if (off < 0) return;
    if (!param.sizeFn.Alive() || param.sizeFn.Raw() != c.function || param.size <= 0) {
        param.sizeFn.Set(c.function);
        param.size = R::FindParamSize(c.function, L"hit");
    }
    const int32_t size = param.size;
    ue_wrap::hit_result::Hit hit;
    if (size <= 0 || !c.locals || !ue_wrap::hit_result::Parse(c.locals + off, size, &hit)) return;
    p.hitComponent.Set(hit.component);
    p.hitLocation = hit.location;
}

// A target parameter the call's frame does not carry leaves nothing to ask about: said once per row, then the call
// runs natively.
sg::Verdict RunUnreadable(const ue_wrap::facts::Function& row, bool& said) {
    if (!said) {
        said = true;
        UE_LOGW("prop_act: %ls.%ls's target parameter is unreadable -- the call runs natively", row.Class(), row.Name());
    }
    return sg::Verdict::Run;
}

// The host's own pocket or hold: a record that waits for its grip is written first, as the body carries off what the copy
// holds. The uses that share HostPre leave the prop where it is, so the record goes on waiting there.
sg::Verdict HostTake(void* target) {
    const sg::Verdict v = HostPre(target);
    if (v == sg::Verdict::Run) coop::prop_save_data::ApplyParkedBeforeTake(target);
    return v;
}

// A take by the player's own hands or pocket: a puppet's body, a robot served for a client, runs untouched.
sg::Verdict PrePocket(const sg::Call& c) {
    coop::net::Session* const s = LinkedSession();
    if (!s || !coop::players::Registry::Get().IsLocal(c.object)) return sg::Verdict::Run;
    static R::ParamOffset sTarget{L"InputPin"};
    static R::ParamOffset sNoNotify{L"noNotify"};
    static bool sSaid = false;
    void* target = nullptr;
    const bool readable = ReadParam(sTarget, c, target);
    if (s->role() == coop::net::Role::Host) return HostTake(target);
    if (!readable) return RunUnreadable(kRowPocket, sSaid);
    EL::ElementId eid = EL::kInvalidId;
    const Gate g = ClientGate(c, target, nullptr, eid);
    if (g != Gate::Ask) return ToVerdict(g);
    Pending p;
    p.eid = eid;
    p.row = kPocket;
    p.target.Set(target);
    uint8_t noNotify = 0;
    ReadParam(sNoNotify, c, noNotify);
    p.noNotify = noNotify != 0;
    Ask(p, PropActFamily::Pocket);
    return sg::Verdict::Cancel;
}

// The target Hold Object takes, by the body's own rule: `manual`, else the grabbed actor when `useHold`, else the one
// looked at. `readable` is false when the frame lacks a parameter that decides it.
void* HoldTarget(const sg::Call& c, bool& readable) {
    static R::ParamOffset sManual{L"manual"};
    static R::ParamOffset sUseHold{L"useHold"};
    void* manual = nullptr;
    readable = ReadParam(sManual, c, manual);
    if (manual) return manual;
    uint8_t useHold = 0;
    readable = ReadParam(sUseHold, c, useHold) && readable;
    if (!useHold) return E::ReadMainPlayerLookAtActor(c.object);
    E::MainPlayerGrabState grab{};
    return E::ReadMainPlayerGrabState(c.object, grab) ? grab.grabbingActor : nullptr;
}

sg::Verdict PreHold(const sg::Call& c) {
    coop::net::Session* const s = LinkedSession();
    if (!s || !coop::players::Registry::Get().IsLocal(c.object)) return sg::Verdict::Run;
    static bool sSaid = false;
    bool readable = true;
    void* const target = HoldTarget(c, readable);
    if (s->role() == coop::net::Role::Host) return HostTake(target);
    if (!readable) return RunUnreadable(kRowHold, sSaid);
    EL::ElementId eid = EL::kInvalidId;
    const Gate g = ClientGate(c, target, nullptr, eid);
    if (g != Gate::Ask) return ToVerdict(g);
    Pending p;
    p.eid = eid;
    p.row = kHold;
    p.target.Set(target);
    Ask(p, PropActFamily::Hold);
    return sg::Verdict::Cancel;
}

// A use of the prop the body runs on: `c.object` is the prop, and on a client every such call is the local player's
// press or the replay's own.
sg::Verdict PreAction(const sg::Call& c, uint8_t row, ActionParams& params, HitParam& hitParam,
                      bool (*destroys)(const sg::Call&)) {
    coop::net::Session* const s = LinkedSession();
    if (!s) return sg::Verdict::Run;
    if (s->role() == coop::net::Role::Host) return HostPre(c.object);
    EL::ElementId eid = EL::kInvalidId;
    const Gate g = ClientGate(c, c.object, destroys, eid);
    if (g != Gate::Ask) return ToVerdict(g);
    Pending p;
    p.eid = eid;
    p.row = row;
    p.target.Set(c.object);
    ReadParam(params.action, c, p.action);
    void* lookAt = nullptr;
    ReadParam(params.lookAt, c, lookAt);
    p.lookAt.Set(lookAt);
    CaptureHit(c, hitParam, p);
    Ask(p, PropActFamily::Use);
    return sg::Verdict::Cancel;
}

sg::Verdict PreFood(const sg::Call& c) { return PreAction(c, kFood, g_foodParams, g_foodHit, &FoodDestroys); }
sg::Verdict PreMre(const sg::Call& c) { return PreAction(c, kUnpack, g_mreParams, g_mreHit, &MreDestroys); }
sg::Verdict PreKit(const sg::Call& c) { return PreAction(c, kUnpack, g_kitParams, g_kitHit, &KitDestroys); }
template <int I>
sg::Verdict PreConvert(const sg::Call& c) {
    return PreAction(c, kConvert, g_convertParams[I], g_convertHit[I], &ConvertDestroys<I>);
}
sg::Verdict PrePills(const sg::Call& c) { return PreAction(c, kPills, g_pillsParams, g_pillsHit, &PillsDestroys); }
// Dev red arm (never set): the ported families' row, under which a client's use of batteries is not asked of the host.
bool AskOff() {
    static const bool off = coop::config::ResolveFlag(coop::config_registry::rows::prop_act_port_ask_off);
    return off;
}
sg::Verdict PreBatts(const sg::Call& c) {
    return AskOff() ? sg::Verdict::Run : PreAction(c, kPills, g_battsParams, g_battsHit, &BattsDestroys);
}
// What a dead snack watch costs: the use runs on the client's copy alone, asked of nobody, and the copies diverge.
constexpr const char* kSnackDead = "a client's use of a world snack runs on its own copy only, unasked, and the copies diverge";

// Dev red arm (never set): the snack family runs native, so a client's use is not asked of the host.
bool SnacksOff() {
    static const bool off = coop::config::ResolveFlag(coop::config_registry::rows::d2a_snacks_off);
    return off;
}
sg::Verdict PreSnack(const sg::Call& c) {
    return SnacksOff() ? sg::Verdict::Run : PreAction(c, kSnack, g_snackParams, g_snackHit, &SnackAsks);
}
sg::Verdict PreBeer(const sg::Call& c) {
    return SnacksOff() ? sg::Verdict::Run : PreAction(c, kSnack, g_beerParams, g_beerHit, &BeerAsks);
}

// The host's own eat, sip or open of a world snack changes what every peer shows: the body ran, so the snack is marked
// for publication (a call the pre cancelled for a reservation never reaches here). The parent's body and the beer's both
// report a beer's call, and the one drain publishes once.
void PostSnackUse(const sg::Call& c, ActionParams& params) {
    coop::net::Session* const s = LinkedSession();
    uint8_t action = 0;
    if (!s || s->role() != coop::net::Role::Host || !ReadParam(params.action, c, action) || action != kEatAction) return;
    coop::snack_act::NoteHostUse(c.object);
}
void PostSnack(const sg::Call& c) { PostSnackUse(c, g_snackParams); }
void PostBeer(const sg::Call& c) { PostSnackUse(c, g_beerParams); }

// The replay passes the hand it finds then, not the one captured here: only the hit and the hand item's name travel.
sg::Verdict PreSoap(const sg::Call& c) {
    coop::net::Session* const s = LinkedSession();
    if (!s) return sg::Verdict::Run;
    if (s->role() == coop::net::Role::Host) return HostPre(c.object);
    EL::ElementId eid = EL::kInvalidId;
    const Gate g = ClientGate(c, c.object, &SoapDestroys, eid);
    if (g != Gate::Ask) return ToVerdict(g);
    Pending p;
    p.eid = eid;
    p.row = kSoap;
    p.target.Set(c.object);
    void* lookAt = nullptr;
    ReadParam(g_soapParams.lookAt, c, lookAt);
    p.lookAt.Set(lookAt);
    ReadParam(g_soapParams.holdPropName, c, p.holdPropName);
    CaptureHit(c, g_soapHit, p);
    Ask(p, PropActFamily::Use);
    return sg::Verdict::Cancel;
}

enum class WatchState : uint8_t { Pending, Registered, Refused, Settled };
struct Watch {
    const ue_wrap::facts::Function& row;
    int tag;
    sg::PreFn pre;
    const char* verb;   // the word for the line a dead watch prints
    WatchState state;
    sg::PostFn post = nullptr;   // after the body ran, when the watch has one
    const char* dead = nullptr;  // what a dead watch costs, when it is not the raw destroy the take and use rows name
};
std::vector<Watch> g_watches = {
    {kRowPocket, kTagPocket, &PrePocket, "take", WatchState::Pending},
    {kRowHold,   kTagHold,   &PreHold,   "take", WatchState::Pending},
    {kRowFood,   kTagFood,   &PreFood,   "use",  WatchState::Pending},
    {kRowMre,    kTagMre,    &PreMre,    "use",  WatchState::Pending},
    {kRowPills,  kTagPills,  &PrePills,  "use",  WatchState::Pending},
    {kRowSoap,   kTagSoap,   &PreSoap,   "use",  WatchState::Pending},
    {kRowSnack,  kTagSnack,  &PreSnack,  "use",  WatchState::Pending, &PostSnack, kSnackDead},
    {kRowBeer,   kTagBeer,   &PreBeer,   "use",  WatchState::Pending, &PostBeer,  kSnackDead},
    {kRowKit,    kTagKit,    &PreKit,    "use",  WatchState::Pending},
    {kRowBatts,  kTagBatts,  &PreBatts,  "use",  WatchState::Pending},
    // The conversion rows, in prop_act_host's kConverts order (which static_asserts it): the notepad is the last.
    {kRowPatty,   kTagConvert,     &PreConvert<0>, "use", WatchState::Pending},
    {kRowSausage, kTagConvert + 1, &PreConvert<1>, "use", WatchState::Pending},
    {kRowBurger,  kTagConvert + 2, &PreConvert<2>, "use", WatchState::Pending},
    {kRowHotdog,  kTagConvert + 3, &PreConvert<3>, "use", WatchState::Pending},
    {kRowBombBox, kTagConvert + 4, &PreConvert<4>, "use", WatchState::Pending},
    {kRowTray,    kTagConvert + 5, &PreConvert<5>, "use", WatchState::Pending},
    {kRowBread,   kTagConvert + 6, &PreConvert<6>, "use", WatchState::Pending},
    {kRowBusterNote, kTagConvert + 7, &PreConvert<7>, "use", WatchState::Pending},
};
bool g_watchesSettled = false;
bool g_familyWatchesAdded = false;

// Says once per watch whether the gate took it. A refusal is final: nothing asks again.
void SettleWatches() {
    if (g_watchesSettled) return;
    bool registered = false;
    for (const Watch& w : g_watches) registered = registered || w.state == WatchState::Registered;
    bool open = false;
    for (Watch& w : g_watches) {
        if (w.state == WatchState::Settled) continue;
        if (w.state == WatchState::Pending) {
            open = true;
        } else if (w.state == WatchState::Registered && sg::NameWatchLive(w.row, w.tag)) {
            w.state = WatchState::Settled;
            UE_LOGI("prop_act: watch %ls.%ls live", w.row.Class(), w.row.Name());
        } else {
            w.state = WatchState::Settled;
            if (w.dead)
                UE_LOGE("prop_act: watch %ls.%ls DEAD -- %s", w.row.Class(), w.row.Name(), w.dead);
            else
                UE_LOGE("prop_act: watch %ls.%ls DEAD -- a client's %s of a shared prop reaches the host as a raw destroy",
                        w.row.Class(), w.row.Name(), w.verb);
        }
    }
    g_watchesSettled = !open;
}

}  // namespace

namespace detail {

Pending& Record() { return g_rec; }

void Close() { g_rec = Pending{}; }

coop::net::Session* SessionPtr() { return g_session; }

}  // namespace detail

namespace internal {

// A watch fires on the game thread. Null while no host link is up.
coop::net::Session* LinkedSession() { return g_session && g_session->connected() ? g_session : nullptr; }

}  // namespace internal

namespace {

std::vector<Pending> g_wanted;      // the wanted-state asks pending, oldest first
bool g_wantedFullSaid = false;

uint16_t NextId() {
    uint16_t id = ++g_nextId;
    if (id == 0) id = ++g_nextId;
    return id;
}

// The player's line says the host could not be asked; the log says which ask it was.
void SayNotSent(uint16_t id, PropActFamily family, uint32_t eid) {
    UE_LOGW("prop_act: ask id %u (family %u, eid %u) was refused by the transport -- not sent", static_cast<unsigned>(id),
            static_cast<unsigned>(family), static_cast<unsigned>(eid));
}

// A wanted-state family's press: a request of its own under a new id, the one pending for the same target superseded and
// withdrawn: a reply already on its way is counted and ignored.
// Deliberate divergence from MTA, which fails a second action while one is in flight (CGame.cpp:3350): a wanted-state press is the
// player changing their mind, so the newest wins and the older answer is dropped.
bool AskWanted(const Pending& filled, PropActFamily family) {
    if (!g_session) return false;
    // What this press gives up goes first: each withdrawal is sent ahead of the new ask, so the host's queue has the room for it
    // (one behind a commit the transport refused is sent after it).
    while (const Pending* const old = NewestWanted(static_cast<uint8_t>(family), filled.eid)) {
        detail::GiveUp(*old, true);
        g_wanted.erase(g_wanted.begin() + (old - g_wanted.data()));
    }
    if (g_wanted.size() >= kMaxWanted) {
        // The oldest is another target's, with no newer ask behind it: given up as one whose wait ran out.
        detail::GiveUp(g_wanted.front(), false);
        g_wanted.erase(g_wanted.begin());
        if (!g_wantedFullSaid) {
            g_wantedFullSaid = true;
            UE_LOGW("prop_act: %zu wanted-state asks are pending -- the oldest is given up (said once)", kMaxWanted);
        }
    }
    const uint16_t id = NextId();
    coop::net::PropActRequestPayload payload{id, static_cast<uint8_t>(family), 0, filled.eid, {}};
    std::memcpy(payload.verb, filled.verb, sizeof(payload.verb));
    if (!g_session->SendReliableToSlot(0, ReliableKind::PropActRequest, &payload, sizeof(payload))) {
        SayNotSent(id, family, filled.eid);
        ShowNotAsked();
        return false;
    }
    g_wanted.push_back(filled);
    Pending& rec = g_wanted.back();
    rec.open = true;
    rec.id = id;
    rec.family = static_cast<uint8_t>(family);
    rec.sentMs = coop::net::NowMs();
    rec.atSend = coop::net::ArrivalsFromHost();
    return true;
}

// A HostRun verb that is no wanted state (a crank): every press is a request of its own with its own reply, none superseding another,
// as many in flight for one target as the family's queueDepth (the host's own cap for the slot, the lane's 2 when it names none). A
// press past it, or past the table, is cancelled and said once.
bool g_inFlightFullSaid = false;

bool AskInFlight(const Pending& filled, PropActFamily family, uint8_t depth) {
    if (!g_session) return false;
    const size_t cap = depth != 0 ? depth : 2;
    size_t same = 0;
    for (const Pending& p : g_wanted) same += p.family == static_cast<uint8_t>(family) && p.eid == filled.eid ? 1 : 0;
    if (same >= cap || g_wanted.size() >= kMaxWanted) {
        if (!g_inFlightFullSaid) {
            g_inFlightFullSaid = true;
            UE_LOGW("prop_act: %zu asks of family %u are in flight for eid %u (%zu in all) -- a press past them is cancelled (said once)",
                    same, static_cast<unsigned>(family), static_cast<unsigned>(filled.eid), g_wanted.size());
        }
        return false;
    }
    const uint16_t id = NextId();
    coop::net::PropActRequestPayload payload{id, static_cast<uint8_t>(family), 0, filled.eid, {}};
    std::memcpy(payload.verb, filled.verb, sizeof(payload.verb));
    if (!g_session->SendReliableToSlot(0, ReliableKind::PropActRequest, &payload, sizeof(payload))) {
        SayNotSent(id, family, filled.eid);
        ShowNotAsked();
        return false;
    }
    g_wanted.push_back(filled);
    Pending& rec = g_wanted.back();
    rec.open = true;
    rec.id = id;
    rec.family = static_cast<uint8_t>(family);
    rec.sentMs = coop::net::NowMs();
    rec.atSend = coop::net::ArrivalsFromHost();
    return true;
}

}  // namespace

const Pending* NewestWanted(uint8_t family, uint32_t eid) {
    for (size_t i = g_wanted.size(); i-- > 0;)
        if (g_wanted[i].family == family && g_wanted[i].eid == eid) return &g_wanted[i];
    return nullptr;
}

bool InFlight(uint8_t family) {
    for (const Pending& p : g_wanted)
        if (p.family == family) return true;
    return false;
}

namespace detail {
std::vector<Pending>& Wanted() { return g_wanted; }
}  // namespace detail

bool Ask(const Pending& filled, PropActFamily family) {
    UE_ASSERT_GAME_THREAD("prop_act_request::Ask");
    if (g_onlyAsk && (family == PropActFamily::Pocket || family == PropActFamily::Hold) && filled.eid != *g_onlyAsk)
        return false;   // [dev] the vacuum drill's seam (dev::OnlyAsk)
    if (const auto* const fam = coop::prop_act_families::Find(static_cast<uint8_t>(family));
        fam && fam->apply == coop::prop_act_families::Apply::HostRun)
        return fam->wanted ? AskWanted(filled, family) : AskInFlight(filled, family, fam->queueDepth);
    // A second press while one is pending is the player's double press: cancelled with nothing sent and no line.
    if (g_rec.open || !g_session) return false;
    const uint16_t id = NextId();
    coop::net::PropActRequestPayload payload{id, static_cast<uint8_t>(family), 0, filled.eid, {}};
    std::memcpy(payload.verb, filled.verb, sizeof(payload.verb));
    if (!g_session->SendReliableToSlot(0, ReliableKind::PropActRequest, &payload, sizeof(payload))) {
        SayNotSent(id, family, filled.eid);
        ShowNotAsked();
        return false;
    }
    g_rec = filled;
    g_rec.open = true;
    g_rec.id = id;
    g_rec.family = static_cast<uint8_t>(family);
    g_rec.sentMs = coop::net::NowMs();
    g_rec.atSend = coop::net::ArrivalsFromHost();
    return true;
}

void Install(coop::net::Session* session) {
    g_session = session;
    namespace PF = coop::prop_act_families;
    for (size_t i = 0; !g_familyWatchesAdded && i < PF::WatchCount(); ++i) {   // the registered families' watches join once
        const PF::WatchDef& d = PF::WatchAt(i);
        g_watches.push_back(Watch{d.row, d.tag, d.pre, d.verb, WatchState::Pending, d.post, d.dead});
    }
    g_familyWatchesAdded = true;
    // The gate refuses a watch it cannot keep for the process; a refused one is said dead at the settle.
    for (Watch& w : g_watches) {
        if (w.state != WatchState::Pending) continue;
        w.state = sg::WatchName(w.row, w.tag, w.pre, w.post) ? WatchState::Registered : WatchState::Refused;
    }
}

void Tick() {
    SettleWatches();
    detail::TickPending();
}

void OnDisconnect() {
    detail::Close();
    g_wanted.clear();
    g_wantedFullSaid = false;
    g_inFlightFullSaid = false;
    g_nextId = 0;
    detail::ResetReplay();
    coop::prop_act_lines::Forget();
}

namespace dev {

uint16_t PendingId() { return g_rec.open ? g_rec.id : (g_wanted.empty() ? uint16_t{0} : g_wanted.front().id); }
void OnlyAsk(std::optional<uint32_t> eid) { g_onlyAsk = eid; }
bool NotReadyShown() { return coop::prop_act_lines::NotReadyShown(); }

}  // namespace dev

}  // namespace coop::prop_act_request
