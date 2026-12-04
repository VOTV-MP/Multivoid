// coop/props/vending_internal.h -- IMPLEMENTATION-PRIVATE (src tree, not include/): what the vending lane's two files share.
// vending_sync.cpp holds the host's half (its reads and judges) and the install; vending_sync_client.cpp the client's
// (its asks, its pending coins, the states it holds for copies not bound); vending_record_gate.cpp the record gate. Game thread only.

#pragma once

#include "coop/net/protocol.h"
#include "coop/props/vending_sync.h"

#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"

#include <cstdint>
#include <string>
#include <vector>

namespace coop::net { class Session; }

namespace coop::vending_sync::detail {

inline constexpr int kTagUsed = 0x56454E31, kTagAction = 0x56454E32, kTagStock = 0x56454E33, kTagGraph = 0x56454E34,
                     kTagLoad = 0x56454E35;   // 'VEN1'..'VEN5'
inline constexpr uint8_t kOpCoin = 1, kOpBuy = 2, kOpChange = 3;
inline constexpr uint8_t kActionBuy = 4, kActionChange = 7;

extern coop::net::Session* g_session;
extern Counts g_counts;

bool IsHost();
bool IsClient();
bool IsVending(void* obj);

template <typename T>
struct Arr {
    T* data;
    int32_t num, max;
};

// A bool property of the machine: the game's bools are bits of a shared byte, so one is read and written under its mask.
struct BoolAt {
    uint8_t* byte = nullptr;
    uint8_t mask = 0;
    bool Get() const { return byte && (*byte & mask) != 0; }
    void Set(bool v) const {
        if (!byte) return;
        *byte = v ? static_cast<uint8_t>(*byte | mask) : static_cast<uint8_t>(*byte & ~mask);
    }
};

// The machine's fields, each at an offset kept per class (reflection::InstanceOffset / BoolOffset), so no call walks the
// properties. Null (or an empty BoolAt) when `m` has none.
int32_t* Balance(void* m);
Arr<int32_t>* Amounts(void* m);
Arr<ue_wrap::reflection::FName>* Items(void* m);
ue_wrap::reflection::FName* LookAtItem(void* m);
BoolAt LookAtButtons(void* m);

// A machine's balance and each item's stock; false when its arrays do not read.
bool ReadAmounts(void* m, int32_t& balance, std::vector<int32_t>& amounts);
// The place in the machine's items of the one named `name` (compared as text, so no name is made), or -1; `item` gets the
// machine's own FName of it.
int32_t ItemByName(void* m, const std::wstring& name, ue_wrap::reflection::FName& item);
coop::net::VendingStatePayload StateOf(uint32_t eid, int32_t balance, const std::vector<int32_t>& amounts, uint8_t granted);

// The host's record gate on a client's own save record of a machine (vending_record_gate.cpp), registered by Install.
void RegisterRecordGate();

// The client's script-gate pre callbacks, registered by Install.
ue_wrap::script_gate::Verdict OnUsedPre(const ue_wrap::script_gate::Call& c);
ue_wrap::script_gate::Verdict OnActionPre(const ue_wrap::script_gate::Call& c);
ue_wrap::script_gate::Verdict OnStockPre(const ue_wrap::script_gate::Call& c);

}  // namespace coop::vending_sync::detail
