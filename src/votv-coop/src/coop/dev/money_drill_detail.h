// coop/dev/money_drill_detail.h -- what the money drill's two files share: the arms, the words the peers say in the chat and
// the verdict. A private header of coop/dev/money_drill*.cpp (src tree, not include/). See coop/dev/money_drill.h.
//
// The words, slot 1 to the host: "C at" (it stands at the ATM), "C ask <leg> <box|basket|bill name>", "C go <leg>",
// "C save", "C end". The host to slot 1: "H ready", "H made <leg> <eid>", "H go <leg>", "H ok <leg>", "H end".

#pragma once

#include "coop/session/rig_verdict.h"

#include <cstdint>
#include <string>

namespace coop::net { class Session; }

namespace coop::dev::money_drill::detail {

inline constexpr const char* kHead = "[MONEY-DRILL] ";
inline constexpr const char* kC = "[MONEY-DRILL] C ";
inline constexpr const char* kH = "[MONEY-DRILL] H ";
inline constexpr uint64_t kStepBoundMs = 180000;  // a step that ends on no event says INVALID after this
inline constexpr float kBillSideCm = -50.f;       // where the host stands a bill by the stand
inline constexpr float kBoxSideCm = 90.f;         // ... and the backpack
inline constexpr float kBasketOutCm = 75.f;       // the basket stands this much farther from the ATM

enum class Mode : uint8_t { Off, Ways, Restart };
Mode TheMode();

// The verdict, said once; nothing of this peer runs after it, and the other peer is told.
void End(coop::rig_verdict::Outcome outcome, const std::string& why);
bool Ended();

void Say(const char* who, const std::string& what);

void HostTick(coop::net::Session& s);
void HostReset();
void ClientTick(coop::net::Session& s, void* me);
void ClientReset();

}  // namespace coop::dev::money_drill::detail
