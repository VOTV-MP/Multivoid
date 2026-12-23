// coop/dev/pack_probe.cpp -- see coop/dev/pack_probe.h.

#include "coop/dev/pack_probe.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/container_fixture.h"
#include "coop/dev/container_route_census.h"
#include "coop/dev/director/input_stub.h"
#include "coop/dev/drill_chat.h"
#include "coop/element/registry.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/puppet_drive.h"
#include "coop/player/remote_player.h"
#include "coop/props/join_membership_sweep.h"
#include "coop/props/prop_drive_stream.h"
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"
#include "ue_wrap/actors/begin_equipment.h"
#include "ue_wrap/actors/container_inventory.h"
#include "ue_wrap/actors/container_view.h"
#include "ue_wrap/actors/inventory.h"
#include "ue_wrap/actors/prop.h"
#include "ue_wrap/actors/prop_use.h"
#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/component_calls.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_attach.h"
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/facts/function_row.h"

#include <windows.h>

#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <utility>
#include <vector>

UE_FACT_FN(kRowEquip, "dev.pack_probe", L"prop_backpack_C", L"equip", Declared);

namespace coop::dev::pack_probe {
namespace {

namespace E   = ue_wrap::engine;
namespace R   = ue_wrap::reflection;
namespace ci  = ue_wrap::container_inventory;
namespace inv = ue_wrap::inventory;
namespace BE  = ue_wrap::begin_equipment;
namespace SR  = ue_wrap::save_record;
namespace sg  = ue_wrap::script_gate;
namespace CF  = coop::dev::container_fixture;
namespace DC  = coop::dev::drill_chat;
namespace RV  = coop::rig_verdict;

constexpr const char* kTag = "pack-probe";

constexpr const wchar_t* kPackPath  = L"/Game/objects/prop_backpack.prop_backpack_C";
constexpr const wchar_t* kPackClass = L"prop_backpack_C";
constexpr const wchar_t* kBoxPath   = L"/Game/objects/prop_container_gembox.prop_container_gembox_C";
constexpr const wchar_t* kBoxClass  = L"prop_container_gembox_C";
constexpr const wchar_t* kDiscPath  = L"/Game/objects/prop_floppyDisc_R.prop_floppyDisc_R_C";
constexpr const wchar_t* kDiscClass = L"prop_floppyDisc_R_C";
constexpr const wchar_t* kDriveClass = L"prop_drive_C";

constexpr uint8_t kOptionOpen  = 0x4;   // the pack's "open" option, which equips while the run key is down
constexpr uint8_t kOptionEquip = 0xC;   // the pack's "equip" option
constexpr int     kTagEquip    = 0x504B5052;   // 'PKPR'

constexpr size_t   kMaxRecords    = 512;
constexpr uint64_t kStepBoundMs   = 40000;    // each wait: past it, INVALID
constexpr uint64_t kSettleBoundMs = 300000;   // a client's world settling: past it, INVALID
constexpr uint64_t kCheckEveryMs  = 250;
constexpr uint64_t kWatchMs       = 10000;    // how long M4 looks for a remake and M3 for a throw-out
constexpr int      kBoxesPerTick  = 4;
constexpr int      kMaxBoxes      = 400;

bool Enabled() {
    static const bool on = coop::config::ResolveFlag(::coop::config_registry::rows::pack_probe);
    return on;
}

// ---- what both halves read --------------------------------------------------------------------

// "2x prop_drive_C, 1x prop_container_gembox_C{3x prop_floppyDisc_R_C}"; "nothing" for none.
std::wstring Tree(const std::vector<SR::SaveRecord>& recs) {
    std::vector<std::pair<std::wstring, int>> kinds;
    for (const auto& r : recs) {
        std::wstring k = r.className;
        if (r.nestedCarried) k += L"{" + Tree(r.nested) + L"}";
        const auto it = std::find_if(kinds.begin(), kinds.end(), [&k](const auto& v) { return v.first == k; });
        if (it == kinds.end()) kinds.emplace_back(std::move(k), 1);
        else ++it->second;
    }
    std::wstring out;
    for (const auto& k : kinds) {
        if (!out.empty()) out += L", ";
        out += std::to_wstring(k.second) + L"x " + k.first;
    }
    return out.empty() ? std::wstring(L"nothing") : out;
}

// The slot a container record names and what is in it, nested containers too.
std::wstring SlotOf(const SR::SaveRecord& r) {
    int32_t index = -1;
    if (!ci::ContainerStackIndex(r, index)) return L"no container record";
    SR::SaveRecord copy = r;
    ci::AttachNested(copy);
    return L"index " + std::to_wstring(index) + L" holds " +
           (copy.nestedCarried ? Tree(copy.nested) : std::wstring(L"unread"));
}

bool OnlyOf(const std::vector<SR::SaveRecord>& recs, const wchar_t* cls, size_t count) {
    if (recs.size() != count) return false;
    for (const auto& r : recs)
        if (r.className != cls) return false;
    return true;
}

uint32_t EidOf(void* actor) {
    const auto eid = coop::element::Registry::Get().EidForActor(actor);
    return eid == coop::element::kInvalidId ? 0u : static_cast<uint32_t>(eid);
}

template <class F>
void ForEachPack(F&& fn) {
    void* cls = ue_wrap::object_index::ClassByName(kPackClass);
    if (!cls) return;
    ue_wrap::object_index::ForEachInstance(cls, [](void* c, void* obj, int32_t) {
        if (!R::IsLive(obj) || R::NameStartsWith(R::NameOf(obj), L"Default__")) return;
        (*static_cast<F*>(c))(obj);
    }, &fn);
}

// ---- the HOST's half --------------------------------------------------------------------------

enum class HostStep : uint8_t { Stand, Fill, Serve, Done };
HostStep g_hostStep = HostStep::Stand;
uint64_t g_hostMs = 0;
ue_wrap::CachedObjRef g_a, g_b, g_c, g_d, g_box;   // the host's actors
bool g_endedA = false, g_endedB = false;

void HostNext(HostStep s) { g_hostStep = s; g_hostMs = ::GetTickCount64(); }

void HostInvalid(const char* why) {
    RV::Say(kTag, RV::Outcome::Invalid, "host: %s", why);
    g_hostStep = HostStep::Done;
}

void* Stand(const wchar_t* path, const ue_wrap::FVector& at) {
    void* out = nullptr;
    if (CF::Spawn(path, at, out) != CF::Spawned::Ok) return nullptr;
    return out;
}

void StepStand(coop::net::Session* s) {
    DC::SeenHas("PACK");   // the history records from the first read on: before the client's first line
    if (!s->IsSlotWorldReady(1)) return;
    void* puppet = coop::puppet_drive::Puppet(1).GetActor();   // spawned once the peer's pose arrives
    ue_wrap::FVector at{};
    if (!puppet || !R::IsLive(puppet) || !E::TryGetActorLocation(puppet, at)) return;
    const ue_wrap::FVector fwd = E::GetActorForwardVector(puppet);
    auto spot = [&](float ahead, float side) {
        return ue_wrap::FVector{at.X + fwd.X * ahead + fwd.Y * side, at.Y + fwd.Y * ahead - fwd.X * side, at.Z + 30.f};
    };
    void* a = Stand(kPackPath, spot(100.f, -105.f));
    void* b = Stand(kPackPath, spot(100.f, -35.f));
    void* c = Stand(kPackPath, spot(100.f, 35.f));
    void* d = Stand(kPackPath, spot(100.f, 105.f));
    void* box = Stand(kBoxPath, spot(170.f, 0.f));
    if (!a || !b || !c || !d || !box) { HostInvalid("a fixture did not spawn as a container"); return; }
    g_a.Set(a), g_b.Set(b), g_c.Set(c), g_d.Set(d), g_box.Set(box);
    UE_LOGI("pack_probe: host: four backpacks and a gem box spawned before the client's puppet");
    HostNext(HostStep::Fill);
}

bool Put(void* pack, void* itemCls, int count, const wchar_t* cls) {
    const int added = CF::Fill(pack, itemCls, count);
    std::vector<SR::SaveRecord> recs;
    void* in = ci::InventoryOf(pack);
    if (added == count && in && ci::ReadContents(in, recs, kMaxRecords) && OnlyOf(recs, cls, count)) return true;
    char why[160];
    std::snprintf(why, sizeof(why), "a container did not take its %d x %ls (put in %d)", count, cls, added);
    HostInvalid(why);
    return false;
}

void StepFill() {
    void *a = g_a.Get(), *b = g_b.Get(), *c = g_c.Get(), *d = g_d.Get(), *box = g_box.Get();
    if (!a || !b || !c || !d || !box) { HostInvalid("a fixture died before it was filled"); return; }
    if (!CF::SlotBound(a) || !CF::SlotBound(b) || !CF::SlotBound(c) || !CF::SlotBound(d) || !CF::SlotBound(box)) {
        if (::GetTickCount64() - g_hostMs > kStepBoundMs) HostInvalid("a container never bound its contents slot");
        return;
    }
    void* drive = R::FindClass(kDriveClass);
    void* disc = ue_wrap::asset_load::LoadObjectByPath(kDiscPath);
    if (!Put(box, disc, 3, kDiscClass) || !Put(a, drive, 2, kDriveClass) || !Put(c, drive, 1, kDriveClass) ||
        !Put(d, disc, 1, kDiscClass))
        return;
    bool nested = false;
    {
        coop::dev::container_route_census::Quiet quiet;   // a fixture's fill is no route the census counts
        nested = CF::AddObject(b, box);
    }
    if (!nested) { HostInvalid("pack B did not take the gem box"); return; }
    E::DestroyActor(box);
    std::vector<SR::SaveRecord> recs;
    std::vector<SR::SaveRecord> inner;
    int32_t index = -1, length = -1;
    if (!ci::ReadContents(ci::InventoryOf(b), recs, kMaxRecords) || !OnlyOf(recs, kBoxClass, 1) ||
        !ci::ContainerStackIndex(recs[0], index) || !ci::ReadStack(index, inner, kMaxRecords, length) ||
        !OnlyOf(inner, kDiscClass, 3)) {
        HostInvalid("pack B's gem box does not read back with its three floppies");
        return;
    }
    UE_LOGI("pack_probe: host: A eid=%u holds 2 drives, B eid=%u a gem box (slot %d) with 3 floppies, C eid=%u a drive, "
            "D eid=%u a floppy", EidOf(a), EidOf(b), index, EidOf(c), EidOf(d));
    DC::Say("PACK staged");
    HostNext(HostStep::Serve);
}

// The client's ask to end a pack the ordinary way, K2_DestroyActor on the host's actor, answered with the tick of the
// destroy: both peers run on one box, so the client can take its copy's end from it.
void Answer(const char* name, ue_wrap::CachedObjRef& ref, bool& done) {
    if (done || !DC::SeenHas(std::string("PACK end ") + name)) return;
    done = true;
    void* pack = ref.Get();
    if (!pack) { HostInvalid("the pack the client asked to end is already gone here"); return; }
    const uint32_t eid = EidOf(pack);
    const unsigned long long at = ::GetTickCount64();
    E::DestroyActor(pack);
    UE_LOGI("pack_probe: host: ended pack %s eid=%u at tick %llu", name, eid, at);
    DC::Say(std::string("PACK ended ") + name + " " + std::to_string(at));
}

void HostTick(coop::net::Session* s) {
    switch (g_hostStep) {
    case HostStep::Stand: StepStand(s); return;
    case HostStep::Fill:  StepFill(); return;
    case HostStep::Serve:
        Answer("B", g_b, g_endedB);
        Answer("A", g_a, g_endedA);
        return;
    case HostStep::Done: return;
    }
}

// ---- the CLIENT's half ------------------------------------------------------------------------

enum class Step : uint8_t { Settle, Find, WaitB, UseC, UseD, Cancel, WaitA, After, FillList, Write, Keep, Done };
Step     g_step = Step::Settle;
uint64_t g_stepMs = 0;
uint64_t g_nextMs = 0;

ue_wrap::CachedObjRef g_mA, g_mB, g_mC, g_mD;   // the client's mirrors
SR::SaveRecord g_record;                        // B's record with its contents, as captured from the mirror
std::wstring g_keyA;
uint32_t g_eidA = 0;

// The equip() watch: whose call it judges, whether it refuses the body, and what it saw.
struct Gate {
    void* target = nullptr;
    bool cancel = false;
    int calls = 0;
    std::wstring caller = L"nobody";
};
Gate g_gate;
bool g_watching = false;

// The answers, for the verdict line.
int g_m1Added = -1, g_m2Equip = -1, g_m2Run = -1, g_m3Kept = -1, g_m3AfterUpdate = -1, g_m4Remade = -1;
unsigned long long g_m4GoneMs = 0;

// M2's first half, said with the second.
std::wstring g_m2First;

// M4.
uint64_t g_goneAt = 0;
unsigned long long g_hostEndedAt = 0;
uint64_t g_logFrom = 0;
bool g_m4Seen = false, g_m4Alive = false, g_m4Unchanged = false;
std::wstring g_m4Caller;

// M3.
int g_boxes = 0;
float g_boxVol = 0.f;
uint64_t g_lostAt = 0;
int g_n0 = 0, g_k0 = 0, g_n1 = 0, g_k1 = 0, g_namesRaw = 0, g_recordsRaw = 0, g_names1 = 0;
float g_volFull = 0.f, g_volRaw = 0.f, g_vol1 = 0.f, g_max1 = 0.f;
bool g_placedWhole = false;

void Next(Step s) { g_step = s; g_stepMs = ::GetTickCount64(); }
bool Expired(uint64_t bound) { return ::GetTickCount64() - g_stepMs > bound; }

void Invalid(const char* step, const char* why) {
    RV::Say(kTag, RV::Outcome::Invalid, "%s: %s", step, why);
    g_step = Step::Done;
}

sg::Verdict PreEquip(const sg::Call& c) {
    if (!g_gate.target || c.object != g_gate.target) return sg::Verdict::Run;
    ++g_gate.calls;
    g_gate.caller = c.callerFunction ? R::ToString(R::NameOf(c.callerFunction)) : std::wstring(L"ProcessEvent");
    return g_gate.cancel ? sg::Verdict::Cancel : sg::Verdict::Run;
}

void WatchOff() {
    if (g_watching) sg::UnwatchName(kRowEquip, kTagEquip, &PreEquip, nullptr);
    g_watching = false;
}

// The mirrors are told apart by what they hold; B also by its gem box's three floppies, placed on this peer.
void FindMirrors() {
    void* found[4] = {};
    ForEachPack([&found](void* obj) {
        void* in = ci::InventoryOf(obj);
        std::vector<SR::SaveRecord> recs;
        if (!EidOf(obj) || !in || !ci::IsWorldInventory(in) || coop::prop_drive_stream::IsParked(obj) ||
            !ci::ReadContents(in, recs, kMaxRecords))
            return;
        if (OnlyOf(recs, kDriveClass, 2)) found[0] = obj;
        else if (OnlyOf(recs, kDriveClass, 1)) found[2] = obj;
        else if (OnlyOf(recs, kDiscClass, 1)) found[3] = obj;
        else if (OnlyOf(recs, kBoxClass, 1)) {
            int32_t index = -1, length = -1;
            std::vector<SR::SaveRecord> inner;
            if (ci::ContainerStackIndex(recs[0], index) && ci::ReadStack(index, inner, kMaxRecords, length) &&
                OnlyOf(inner, kDiscClass, 3))
                found[1] = obj;
        }
    });
    g_mA.Set(found[0]), g_mB.Set(found[1]), g_mC.Set(found[2]), g_mD.Set(found[3]);
}

// The worn backpack's equipment slot, -1 for none.
int WornSlot(const inv::PlayerInventory& p) {
    for (size_t i = 0; i < p.equipment.size(); ++i)
        if (p.equipment[i].data.className == kPackClass) return static_cast<int>(i);
    return -1;
}

std::wstring WornKey() {
    inv::PlayerInventory p;
    if (!inv::ReadAll(p)) return L"unread";
    const int i = WornSlot(p);
    return i < 0 ? std::wstring(L"none") : p.equipment[i].data.key;
}

void StepFind() {
    if (!g_watching) g_watching = sg::WatchName(kRowEquip, kTagEquip, &PreEquip, nullptr);
    FindMirrors();
    void* a = g_mA.Get();
    void* b = g_mB.Get();
    if (!a || !b || !g_mC.Get() || !g_mD.Get()) {
        if (Expired(kStepBoundMs)) {
            char why[160];
            std::snprintf(why, sizeof(why), "the mirrors never held their fills (A %d B %d C %d D %d)", a ? 1 : 0,
                          b ? 1 : 0, g_mC.Get() ? 1 : 0, g_mD.Get() ? 1 : 0);
            Invalid("M1 find", why);
        }
        return;
    }
    inv::PlayerInventory mine;
    if (!inv::ReadAll(mine)) { Invalid("M1 find", "the client's inventory does not read"); return; }
    bool pocketed = false;
    for (const auto& r : mine.inventory) pocketed = pocketed || r.className == kPackClass;
    if (WornSlot(mine) >= 0 || pocketed) { Invalid("M1 find", "the client carries a backpack already"); return; }
    g_keyA = ue_wrap::prop::GetKeyString(a);
    g_eidA = EidOf(a);
    if (!SR::CaptureRecord(b, g_record) || ci::AttachNested(g_record) != ci::NestRead::Whole || !g_record.nestedCarried) {
        Invalid("M1 capture", "B's record did not capture with its contents from the mirror");
        return;
    }
    if (!OnlyOf(g_record.nested, kBoxClass, 1) || !OnlyOf(g_record.nested[0].nested, kDiscClass, 3)) {
        Invalid("M1 capture", "the captured record does not carry the gem box with its three floppies");
        return;
    }
    UE_LOGI("pack_probe: captured B from its mirror eid=%u key=%ls holding %ls", EidOf(b), g_record.key.c_str(),
            Tree(g_record.nested).c_str());
    DC::Say("PACK end B");   // two actors must not share the key while the record is given back
    Next(Step::WaitB);
}

// M1: the record given back on the live world, then the pack taken off.
void GiveBack() {
    SR::SaveRecord filed = g_record;
    const bool placed = ci::PlaceNested(inv::ResolveSaveSlot(), filed, SR::ClassLoad::Immediate);
    int32_t gave = -1;
    ci::ContainerStackIndex(filed, gave);
    filed.nestedCarried = false;   // placed (or not): the record writer must not place it a second time
    filed.nested.clear();
    bool added = false;
    if (!BE::GiveRecord(filed, added)) { Invalid("M1 give", "AddEquipment did not run"); return; }
    inv::PlayerInventory now;
    if (!inv::ReadAll(now)) { Invalid("M1 give", "the equipment does not read after AddEquipment"); return; }
    const int slot = WornSlot(now);
    g_m1Added = added ? 1 : 0;
    if (!added || slot < 0) {
        UE_LOGI("pack_probe: M1 PlaceNested=%d (slot index %d) AddEquipment=%d worn=%d: nothing to take off",
                placed ? 1 : 0, gave, added ? 1 : 0, slot >= 0 ? 1 : 0);
        return;
    }
    const inv::EquipRecord worn = now.equipment[slot];
    const std::wstring wornSlot = SlotOf(worn.data);
    bool removed = false;
    if (!BE::TakeOff(slot, removed)) { Invalid("M1 take off", "RemoveEquipment did not run"); return; }
    inv::PlayerInventory after;
    if (!inv::ReadAll(after)) { Invalid("M1 take off", "the inventory does not read after RemoveEquipment"); return; }
    const char* where = "nowhere";
    std::wstring offKey = L"none", offSlot = L"nothing to read";
    for (const auto& r : after.inventory) {
        if (r.className != kPackClass) continue;
        where = "in the inventory list";
        offKey = r.key;
        offSlot = SlotOf(r);
    }
    if (offKey == L"none") {
        ForEachPack([&](void* obj) {
            if (ue_wrap::prop::GetKeyString(obj) != g_record.key) return;
            SR::SaveRecord r;
            where = "an actor in the world";
            offKey = g_record.key;
            if (SR::CaptureRecord(obj, r)) offSlot = SlotOf(r);
        });
    }
    const bool blank = slot < static_cast<int>(after.equipment.size()) && after.equipment[slot].data.className.empty();
    UE_LOGI("pack_probe: M1 PlaceNested=%d (slot index %d) AddEquipment=1 worn slot=%d name=%ls entry key=%ls record "
            "key=%ls tag=%ls, %ls | RemoveEquipment=%d, the pack is %s key=%ls, %ls, equipment slot blank=%d | captured "
            "key=%ls kept: worn=%d taken off=%d",
            placed ? 1 : 0, gave, slot, worn.propName.c_str(), worn.propKey.c_str(), worn.data.key.c_str(),
            worn.tag.c_str(), wornSlot.c_str(), removed ? 1 : 0, where, offKey.c_str(), offSlot.c_str(), blank ? 1 : 0,
            g_record.key.c_str(), worn.data.key == g_record.key ? 1 : 0, offKey == g_record.key ? 1 : 0);
}

void StepWaitB() {
    if (g_mB.Get()) {
        if (Expired(kStepBoundMs)) Invalid("M1 end", "the host's end of pack B never removed the mirror");
        return;
    }
    GiveBack();
    if (g_step != Step::Done) Next(Step::UseC);
}

// The pack's own option entry, the one a press reaches (actionOptionIndex).
bool Press(void* player, void* pack, uint8_t option) {
    ue_wrap::FVector at{};
    E::TryGetActorLocation(pack, at);
    return ue_wrap::prop_use::CallActionOptionIndex(pack, player, nullptr, at, option, nullptr);
}

// The same with the run key down, pressed and released by the game's own input events. False, `why` set, when it was
// not down or the option did not run.
bool PressWithRun(void* player, void* pack, const char*& why) {
    static coop::director::InputStub down{L"InpActEvt_run_K2Node_InputActionEvent_8"};
    static coop::director::InputStub up{L"InpActEvt_run_K2Node_InputActionEvent_9"};
    if (!coop::director::PressInputEvent(player, down)) { why = "the run key's input event did not run"; return false; }
    bool run = false;
    E::ReadInputRun(player, run);
    const bool ran = run && Press(player, pack, kOptionOpen);
    coop::director::PressInputEvent(player, up);
    if (!run) why = "the run key did not set input_run";
    else if (!ran) why = "the pack's option did not run";
    return ran;
}

void StepUseC() {
    if (!g_watching || !sg::NameWatchLive(kRowEquip, kTagEquip)) {
        if (Expired(kStepBoundMs)) Invalid("M2 watch", "the equip() watch never went live");
        return;
    }
    void* player = coop::players::Registry::Get().Local();
    void* pack = g_mC.Get();
    if (!pack) { Invalid("M2 equip option", "pack C's mirror died before the use"); return; }
    const bool sim = E::IsActorRootSimulatingPhysics(pack);
    g_gate = Gate{pack, false};
    const bool ran = Press(player, pack, kOptionEquip);
    g_gate.target = nullptr;
    if (!ran) { Invalid("M2 equip option", "the pack's option did not run"); return; }
    g_m2Equip = g_gate.calls > 0 ? 1 : 0;
    g_m2First = L"option 0xC on C: simulating=" + std::to_wstring(sim ? 1 : 0) + L" equip() seen=" +
                std::to_wstring(g_gate.calls) + L" called by " + g_gate.caller + L", the pack's actor alive after=" +
                std::to_wstring(g_mC.Get() ? 1 : 0) + L", worn key=" + WornKey();
    Next(Step::UseD);
}

void StepUseD() {
    void* player = coop::players::Registry::Get().Local();
    void* pack = g_mD.Get();
    if (!pack) { Invalid("M2 run key", "pack D's mirror died before the use"); return; }
    const std::wstring wornBefore = WornKey();
    g_gate = Gate{pack, false};
    const char* why = "";
    const bool ran = PressWithRun(player, pack, why);
    g_gate.target = nullptr;
    if (!ran) { Invalid("M2 run key", why); return; }
    g_m2Run = g_gate.calls > 0 ? 1 : 0;
    UE_LOGI("pack_probe: M2 %ls | option 0x4 with input_run on D: equip() seen=%d called by %ls, the pack's actor alive "
            "after=%d, worn key=%ls (before it %ls)", g_m2First.c_str(), g_gate.calls, g_gate.caller.c_str(),
            g_mD.Get() ? 1 : 0, WornKey().c_str(), wornBefore.c_str());
    Next(Step::Cancel);
}

uint64_t LogSize() {
    ue_wrap::log::Flush();
    std::ifstream f(std::filesystem::path(ue_wrap::log::CurrentPath()), std::ios::binary | std::ios::ate);
    return f ? static_cast<uint64_t>(f.tellg()) : 0;
}

// The warnings and errors this process logged past byte `from` of its log, and the first of them.
struct Noise {
    int warns = 0, errors = 0;
    std::string first;
};
Noise NoiseSince(uint64_t from) {
    Noise n;
    ue_wrap::log::Flush();
    std::ifstream f(std::filesystem::path(ue_wrap::log::CurrentPath()), std::ios::binary);
    f.seekg(static_cast<std::streamoff>(from));
    for (std::string line; std::getline(f, line);) {
        const bool warn = line.find("[WARN ]") != std::string::npos;
        const bool error = line.find("[ERROR]") != std::string::npos;
        if (!warn && !error) continue;
        if (warn) ++n.warns;
        else ++n.errors;
        if (n.first.empty()) n.first = line.substr(0, 200);
    }
    return n;
}

void StepCancel() {
    void* player = coop::players::Registry::Get().Local();
    void* pack = g_mA.Get();
    if (!pack) { Invalid("M4 cancel", "pack A's mirror died before the use"); return; }
    const std::wstring wornBefore = WornKey();
    g_logFrom = LogSize();
    g_gate = Gate{pack, true};
    const char* why = "";
    const bool ran = PressWithRun(player, pack, why);
    g_gate.target = nullptr;
    if (!ran) { Invalid("M4 cancel", why); return; }
    if (g_gate.calls == 0) { Invalid("M4 cancel", "the gate never saw equip(), so nothing was cancelled"); return; }
    g_m4Seen = true;
    g_m4Caller = g_gate.caller;
    g_m4Alive = g_mA.Get() != nullptr;
    g_m4Unchanged = WornKey() == wornBefore;
    g_goneAt = 0;
    g_hostEndedAt = 0;
    DC::Say("PACK end A");
    Next(Step::WaitA);
}

// Per tick: the copy's end is timed where it happens; the host's line with its own destroy's tick may come after.
void StepWaitA() {
    if (!g_goneAt && !g_mA.Get()) g_goneAt = ::GetTickCount64();
    std::string rest;
    if (!g_hostEndedAt && DC::SeenRestOf("PACK ended A ", &rest)) g_hostEndedAt = std::strtoull(rest.c_str(), nullptr, 10);
    if (g_goneAt && g_hostEndedAt) {
        g_m4GoneMs = g_goneAt > g_hostEndedAt ? g_goneAt - g_hostEndedAt : 0;
        g_m4Remade = 0;
        Next(Step::After);
        return;
    }
    if (Expired(kStepBoundMs))
        Invalid("M4 end", g_hostEndedAt ? "the guest's copy of pack A still stands after the host ended it"
                                        : "the host never said it ended pack A");
}

// Ten seconds for anything that would make the pack again.
void StepAfter() {
    int standing = 0;
    ForEachPack([&standing](void* obj) {
        if ((g_eidA && EidOf(obj) == g_eidA) || ue_wrap::prop::GetKeyString(obj) == g_keyA) ++standing;
    });
    if (standing > g_m4Remade) g_m4Remade = standing;   // the most seen at once
    if (!Expired(kWatchMs)) return;
    const Noise noise = NoiseSince(g_logFrom);
    UE_LOGI("pack_probe: M4 equip() on A cancelled: seen=%d called by %ls, actor alive after=%d, worn unchanged=%d | the "
            "guest's copy gone %llu ms after the host's destroy | packs of A's eid=%u or key=%ls standing in the next "
            "%llu ms: %d | the mod's lines from the use to here: WARN=%d ERROR=%d%s%s",
            g_m4Seen ? 1 : 0, g_m4Caller.c_str(), g_m4Alive ? 1 : 0, g_m4Unchanged ? 1 : 0, g_m4GoneMs, g_eidA,
            g_keyA.c_str(), static_cast<unsigned long long>(kWatchMs), g_m4Remade, noise.warns, noise.errors,
            noise.first.empty() ? "" : " first: ", noise.first.c_str());
    g_boxes = 0;
    g_boxVol = 0.f;
    Next(Step::FillList);
}

// The list filled by the game's own addObject until it refuses a gem box for volume.
void StepFillList() {
    void* own = ue_wrap::container_view::OwnInventory();
    void* boxCls = ue_wrap::asset_load::LoadObjectByPath(kBoxPath);
    ue_wrap::FVector at{};
    if (!own || !boxCls || !E::TryGetActorLocation(own, at)) {
        Invalid("M3 fill", "the player's own inventory or the gem box class is missing");
        return;
    }
    for (int i = 0; i < kBoxesPerTick; ++i) {
        ci::PutTerms before{}, after{};
        if (!ci::ReadPutTerms(own, before)) { Invalid("M3 fill", "the inventory's volume does not read"); return; }
        bool took = false;
        {
            coop::dev::container_route_census::Quiet quiet;
            void* box = E::SpawnActor(boxCls, {at.X, at.Y, at.Z + 200.f});
            if (!box) { Invalid("M3 fill", "a gem box did not spawn"); return; }
            took = CF::AddObject(own, box);
            E::DestroyActor(box);
        }
        if (!ci::ReadPutTerms(own, after)) { Invalid("M3 fill", "the inventory's volume does not read"); return; }
        if (took) {
            g_boxVol = after.currVol - before.currVol;
            if (++g_boxes % 20 == 0)
                UE_LOGI("pack_probe: M3 filling: %d gem boxes, volume %.0f of %.0f", g_boxes, after.currVol, after.maxVol);
            if (g_boxes >= kMaxBoxes) { Invalid("M3 fill", "the list still took gem boxes at the drill's cap"); return; }
            continue;
        }
        if (g_boxes == 0 || before.currVol + g_boxVol <= before.maxVol) {
            char why[160];
            std::snprintf(why, sizeof(why), "addObject refused a gem box with room left (%d in, volume %.0f of %.0f)",
                          g_boxes, before.currVol, before.maxVol);
            Invalid("M3 fill", why);
            return;
        }
        g_volFull = before.currVol;
        Next(Step::Write);
        return;
    }
}

// The list's records, and how many of them are B's pack.
bool CountList(int& records, int& packs) {
    inv::LivePersonalStore live;
    if (!inv::ReadLivePersonalStore(live)) return false;
    records = static_cast<int>(live.records.size());
    packs = 0;
    for (const auto& r : live.records)
        if (r.className == kPackClass && r.key == g_record.key) ++packs;
    return true;
}

// M3: the record written into the list as the join's apply writes a profile (ApplyToSaveObject), then the names and the
// volume re-derived, which on a join the world's own BeginPlay does.
void StepWrite() {
    void* own = ue_wrap::container_view::OwnInventory();
    void* list = own ? ci::InventoryOf(own) : nullptr;
    inv::PlayerInventory mine;
    if (!list || !inv::ReadAll(mine) || !CountList(g_n0, g_k0)) {
        Invalid("M3 write", "the client's inventory does not read");
        return;
    }
    mine.inventory.push_back(g_record);
    if (!inv::ApplyToSaveObject(inv::ResolveSaveSlot(), mine, &g_placedWhole)) {
        Invalid("M3 write", "the apply wrote nothing");
        return;
    }
    int32_t names = -1;
    int packs = 0;
    if (!CountList(g_recordsRaw, packs) || !ci::ReadNameCount(own, names) || !ci::CurrentVolume(list, g_volRaw)) {
        Invalid("M3 write", "the list does not read after the write");
        return;
    }
    g_namesRaw = names;
    ci::RederiveShownState(own, list);
    if (!CountList(g_n1, g_k1) || !ci::ReadNameCount(own, names) || !ci::CurrentVolume(list, g_vol1) ||
        !ci::MaxVolume(list, g_max1)) {
        Invalid("M3 write", "the list does not read after the re-derive");
        return;
    }
    g_names1 = names;
    g_lostAt = 0;
    Next(Step::Keep);
}

void Verdict() {
    RV::Say(kTag, RV::Outcome::Pass,
            "measured: M1 added=%d, M2 equip seen by option 0xC=%d and by the run key=%d, M3 kept ten seconds=%d and "
            "after updateEquipment=%d, M4 copy gone %llu ms, packs remade=%d",
            g_m1Added, g_m2Equip, g_m2Run, g_m3Kept, g_m3AfterUpdate, g_m4GoneMs, g_m4Remade);
    g_step = Step::Done;
    WatchOff();
}

// Ten seconds of watching, then the game's own updateEquipment, which every equip and take-off runs and which re-reads
// the list's volume limit and takes out what is past it.
void StepKeep() {
    int n = 0, k = 0;
    if (!CountList(n, k)) { Invalid("M3 watch", "the list stopped reading"); return; }
    if (!g_lostAt && (n < g_n1 || k < g_k1)) g_lostAt = ::GetTickCount64() - g_stepMs;
    if (!Expired(kWatchMs)) return;
    g_m3Kept = g_lostAt ? 0 : 1;
    void* own = ue_wrap::container_view::OwnInventory();
    void* list = own ? ci::InventoryOf(own) : nullptr;
    void* player = coop::players::Registry::Get().Local();
    if (!list || !ue_wrap::component_calls::CallParamlessNamed(player, L"updateEquipment")) {
        Invalid("M3 update", "updateEquipment did not run");
        return;
    }
    int n2 = 0, k2 = 0, standing = 0;
    int32_t names = -1;
    float vol = 0.f, max = 0.f;
    if (!CountList(n2, k2) || !ci::ReadNameCount(own, names) || !ci::CurrentVolume(list, vol) || !ci::MaxVolume(list, max)) {
        Invalid("M3 update", "the list does not read after updateEquipment");
        return;
    }
    ForEachPack([&standing](void* obj) {
        if (ue_wrap::prop::GetKeyString(obj) == g_record.key) ++standing;
    });
    g_m3AfterUpdate = k2 >= g_k1 ? 1 : 0;
    UE_LOGI("pack_probe: M3 list filled by the game's addObject with %d gem boxes (%.0f each) to volume %.0f, the next "
            "refused | the join's write: records %d -> %d, B's pack %d -> %d, contents placed=%d; before the re-derive "
            "names=%d for %d records, volume %.0f; after it names=%d, volume %.0f of %.0f | kept ten seconds=%d (first "
            "loss at %llu ms) | after updateEquipment: records=%d names=%d B's pack=%d packs of its key standing=%d, "
            "volume %.0f of %.0f",
            g_boxes, g_boxVol, g_volFull, g_n0, g_n1, g_k0, g_k1, g_placedWhole ? 1 : 0, g_namesRaw, g_recordsRaw,
            g_volRaw, g_names1, g_vol1, g_max1, g_m3Kept, static_cast<unsigned long long>(g_lostAt), n2, names, k2,
            standing, vol, max);
    Verdict();
}

// The client is a player in a settled world, and the streams and the load's tail are done.
bool Settled() {
    return coop::net_pump::HasAnnouncedWorldReady() &&
           coop::join_progress::CurrentPhase() == coop::join_progress::Phase::Idle && coop::net_pump::IsWorldSettled() &&
           coop::join_membership_sweep::HasLoadTailQuiesced();
}

void ClientTick() {
    if (g_step == Step::Done) return;
    // The chat history records from the first read on: armed before the host's first line.
    if (g_step == Step::Settle) DC::SeenHas("PACK");
    if (!coop::players::Registry::Get().Local()) return;
    // The copy's end and the fill run every tick; every other step reads a few times a second.
    if (g_step != Step::WaitA && g_step != Step::FillList) {
        const uint64_t now = ::GetTickCount64();
        if (now < g_nextMs) return;
        g_nextMs = now + kCheckEveryMs;
    }
    switch (g_step) {
    case Step::Settle:
        if (!g_stepMs) g_stepMs = ::GetTickCount64();
        if (Settled() && DC::SeenHas("PACK staged")) {
            UE_LOGI("pack_probe: client: settled, the host's packs are staged");
            Next(Step::Find);
        } else if (Expired(kSettleBoundMs)) {
            Invalid("settle", "this peer's world never settled or the host never staged the packs");
        }
        return;
    case Step::Find:     StepFind(); return;
    case Step::WaitB:    StepWaitB(); return;
    case Step::UseC:     StepUseC(); return;
    case Step::UseD:     StepUseD(); return;
    case Step::Cancel:   StepCancel(); return;
    case Step::WaitA:    StepWaitA(); return;
    case Step::After:    StepAfter(); return;
    case Step::FillList: StepFillList(); return;
    case Step::Write:    StepWrite(); return;
    case Step::Keep:     StepKeep(); return;
    case Step::Done:     return;
    }
}

}  // namespace

void Tick(coop::net::Session* s) {
    if (!Enabled() || !s) return;
    if (s->role() == coop::net::Role::Host) HostTick(s);
    else if (s->connected()) ClientTick();
}

void OnDisconnect() {
    if (!Enabled()) return;
    WatchOff();
    g_hostStep = HostStep::Stand;
    g_hostMs = 0;
    g_endedA = g_endedB = false;
    g_step = Step::Settle;
    g_stepMs = g_nextMs = 0;
    for (ue_wrap::CachedObjRef* ref : {&g_a, &g_b, &g_c, &g_d, &g_box, &g_mA, &g_mB, &g_mC, &g_mD}) ref->Reset();
    g_record = SR::SaveRecord{};
    g_gate = Gate{};
}

}  // namespace coop::dev::pack_probe
