// ue_wrap/devices/atm.cpp -- see ue_wrap/devices/atm.h.

#include "ue_wrap/devices/atm.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/world/world_singleton.h"

#include <cstring>

namespace ue_wrap::atm {
namespace {

namespace R = reflection;

// A TMap<FName,int32> as UE 4.27 lays it out: the set's sparse array first, its element array head (data, num, max),
// then the allocation bits (a 4-word inline bit array, its heap pointer, its bit count and capacity), then the first
// free index and the count of free ones. An element is the pair (FName 8, int32 4) then the hash's next id and index.
struct ArrayHead {
    uint8_t* data;
    int32_t num;
    int32_t max;
};
constexpr size_t kNumFreeAt = 52;      // after the head (16), the bits (32) and FirstFreeIndex (4)
constexpr size_t kElementStride = 20;
constexpr size_t kValueAt = 8;

uint8_t* MapAt(void* obj, R::InstanceOffset& field) {
    const int32_t off = obj ? field.Of(obj) : -1;
    return off >= 0 ? static_cast<uint8_t*>(obj) + off : nullptr;
}

uint8_t* ScreenList(void* screen) {
    static R::InstanceOffset s{L"billist"};
    return MapAt(screen, s);
}

// The map's elements and their count when it is packed (no free slot) and holds at most `maxBills`.
bool Packed(uint8_t* map, size_t maxBills, uint8_t*& data, int32_t& num) {
    data = nullptr;
    num = 0;
    if (!map) return false;
    const ArrayHead* const head = reinterpret_cast<const ArrayHead*>(map);
    int32_t numFree = 0;
    std::memcpy(&numFree, map + kNumFreeAt, sizeof(numFree));
    if (numFree != 0 || head->num < 0 || static_cast<size_t>(head->num) > maxBills || (head->num && !head->data))
        return false;
    data = head->data;
    num = head->num;
    return true;
}

bool ReadList(uint8_t* map, std::vector<Bill>& out, size_t maxBills) {
    out.clear();
    uint8_t* data = nullptr;
    int32_t num = 0;
    if (!Packed(map, maxBills, data, num)) return false;
    for (int32_t i = 0; i < num; ++i) {
        const uint8_t* const e = data + static_cast<size_t>(i) * kElementStride;
        Bill b;
        std::memcpy(&b.name, e, sizeof(b.name));
        std::memcpy(&b.count, e + kValueAt, sizeof(b.count));
        if (b.name.ComparisonIndex == 0) {
            out.clear();
            return false;
        }
        out.push_back(b);
    }
    return true;
}

bool WriteCounts(uint8_t* map, const std::vector<int32_t>& counts, size_t maxBills) {
    uint8_t* data = nullptr;
    int32_t num = 0;
    if (!Packed(map, maxBills, data, num) || static_cast<size_t>(num) != counts.size()) return false;
    for (int32_t i = 0; i < num; ++i)
        std::memcpy(data + static_cast<size_t>(i) * kElementStride + kValueAt, &counts[static_cast<size_t>(i)], sizeof(int32_t));
    return true;
}

}  // namespace

bool IsAtm(void* actor) {
    if (!actor || !R::IsLive(actor)) return false;
    for (void* cls = R::ClassOf(actor); cls; cls = R::SuperStructOf(cls))
        if (R::ToString(R::NameOf(cls)) == L"atm_C") return true;
    return false;
}

void* Screen(void* atm) {
    // The ATM copies mainGamemode.atm into `interface` at its BeginPlay, which can run before the game mode made the
    // screen: the game mode's own field is read when the ATM's is empty.
    static R::InstanceOffset s{L"interface"}, sMode{L"atm"};
    const auto read = [](void* obj, R::InstanceOffset& field) -> void* {
        const int32_t off = obj ? field.Of(obj) : -1;
        void* const v = off >= 0 ? *reinterpret_cast<void* const*>(static_cast<const uint8_t*>(obj) + off) : nullptr;
        return v && R::IsLive(v) ? v : nullptr;
    };
    if (!atm) return nullptr;
    if (void* const own = read(atm, s)) return own;
    return read(ue_wrap::world_singleton::Gamemode(), sMode);
}

bool IsBusy(void* atm) {
    static R::BoolOffset s{L"isBusy"};
    int32_t off = -1;
    uint8_t mask = 0;
    if (!atm || !s.Of(atm, off, mask) || off < 0 || !mask) return false;
    return (static_cast<const uint8_t*>(atm)[off] & mask) != 0;
}

bool ReadScreenBills(void* screen, std::vector<Bill>& out, size_t maxBills) { return ReadList(ScreenList(screen), out, maxBills); }
bool ReadBillMap(const uint8_t* map, std::vector<Bill>& out, size_t maxBills) {
    return ReadList(const_cast<uint8_t*>(map), out, maxBills);
}

bool WriteScreenCounts(void* screen, const std::vector<int32_t>& counts, size_t maxBills) {
    return WriteCounts(ScreenList(screen), counts, maxBills);
}

bool BillCost(void* screen, int32_t index, int32_t& cost) {
    cost = 0;
    if (!screen) return false;
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(screen), L"getBillCost"));
    if (!f.valid() || !f.Set<int32_t>(L"type", index) || !ue_wrap::Call(screen, f)) return false;
    cost = f.Get<int32_t>(L"cost");
    return true;
}

bool WithdrawScreenList(void* atm, void* screen) {
    uint8_t* const list = ScreenList(screen);
    void* const fn = atm ? R::FindDispatchFunctionCached(R::ClassOf(atm), L"withdraw") : nullptr;
    const int32_t size = fn ? R::FindParamSize(fn, L"list") : -1;
    if (!list || size <= 0) return false;
    // The parameter is a bitwise view of the screen's map: the event's stub copies it into its own frame and the
    // ATM's withdrawList, and the caller's buffer is never destroyed (ParamFrame holds raw bytes).
    ue_wrap::ParamFrame f(fn);
    return f.valid() && f.SetRaw(L"list", list, size) && ue_wrap::Call(atm, f);
}

bool DepositAs(void* atm, void* player, const std::wstring& name) {
    static R::InstanceOffset sName{L"holding_name"}, sActor{L"holding_actor"};
    const int32_t on = player ? sName.Of(player) : -1;
    const int32_t oa = player ? sActor.Of(player) : -1;
    if (!atm || on < 0 || oa < 0) return false;
    auto* const nameAt = reinterpret_cast<R::FName*>(static_cast<uint8_t*>(player) + on);
    auto* const actorAt = reinterpret_cast<void**>(static_cast<uint8_t*>(player) + oa);
    const R::FName bill = ue_wrap::fname_utils::StringToFName(name);
    if (bill.ComparisonIndex == 0) return false;
    const R::FName savedName = *nameAt;
    void* const savedActor = *actorAt;
    *nameAt = bill;
    *actorAt = nullptr;
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(atm), L"playerUsedOn"));
    const bool ran = f.valid() && f.Set<void*>(L"player", player) && f.Set<R::FName>(L"holdPropName", bill) &&
                     ue_wrap::Call(atm, f);
    if (R::IsLive(player)) {
        *nameAt = savedName;
        *actorAt = savedActor;
    }
    return ran;
}

}  // namespace ue_wrap::atm
