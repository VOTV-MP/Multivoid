// coop/dev/prop_act_port_drill_touch.cpp -- the Touch family's arm of the ported families' drill (coop/dev/prop_act_port_drill):
// presses on props of no state family, each judged at the host's run; and a safe's opening by its typed code, by a wrong one and by
// a hacksaw; and the gate arm of a dirty jar's wash (host-only, on a client's copy). See coop/props/prop_act_touch.

#include "prop_act_port_drill_detail.h"

#include "coop/net/protocol.h"
#include "coop/props/prop_act_port_dev.h"
#include "coop/props/prop_act_request.h"
#include "coop/props/prop_act_state.h"

#include "ue_wrap/core/field_io.h"
#include "ue_wrap/core/reflection.h"

#include <cstring>
#include <cwchar>
#include <string>

namespace coop::dev::prop_act_port_drill::detail {
namespace {

namespace R   = ue_wrap::reflection;
namespace FIO = ue_wrap::field_io;
namespace RV  = coop::rig_verdict;

constexpr uint8_t kTouch = static_cast<uint8_t>(coop::net::PropActFamily::Touch);
constexpr const wchar_t* kCode = L"48271950";        // the code of the host's safes
constexpr const wchar_t* kOtherCode = L"05917284";   // a code the host's safes do not hold

constexpr uint8_t kOpSafe = 4;   // prop_act_touch's op of a safe's opening: its verb[1] the code's length, the code after it

std::wstring Password(void* safe) {
    const int32_t off = safe ? R::FindPropertyOffset(R::ClassOf(safe), L"password") : -1;
    return off >= 0 ? FIO::ReadFStringAt(safe, off) : std::wstring();
}
// HOST: the safe's own code is set before its state is told, so every copy takes it: the asker types what its own copy holds.
void SeedCode(void* safe) {
    const int32_t off = safe ? R::FindPropertyOffset(R::ClassOf(safe), L"password") : -1;
    if (off < 0 || !FIO::WriteFStringField(safe, off, kCode)) return Finish(RV::Outcome::Invalid, "the host could not set a safe's code");
    coop::prop_act_state::Changed(safe);
}
// ASKER: its copy shows the host's code.
bool ShowsCode(void* safe) { return Password(safe) == kCode; }
bool Locked(void* safe) {
    int32_t off = -1;
    uint8_t mask = 0;
    return safe && R::FindBoolProperty(R::ClassOf(safe), L"locked", off, mask) && off >= 0 &&
           (static_cast<const uint8_t*>(safe)[off] & mask) != 0;
}
bool Unlocked(void* safe) { return safe && !Locked(safe); }

// The asker types the code its own copy holds (the host's) at its copy's door as the safe's own screen does: the door holds it in
// `pass` and runs its checkPass, whose accepted code runs the safe's `opened`, which asks the host.
bool TypeRight(void* safe, uint32_t) {
    const int32_t doorOff = safe ? R::FindPropertyOffset(R::ClassOf(safe), L"doorObj") : -1;
    void* const door = doorOff >= 0 ? *reinterpret_cast<void* const*>(static_cast<const char*>(safe) + doorOff) : nullptr;
    const int32_t passOff = door && R::IsLive(door) ? R::FindPropertyOffset(R::ClassOf(door), L"pass") : -1;
    return passOff >= 0 && FIO::WriteFStringField(door, passOff, Password(safe)) && CallNoArgs(door, L"checkPass");
}
// A different code reaches the host only as an ask of the asker's own making: its copy's door refuses it before `opened` runs.
bool AskWrongCode(void* safe, uint32_t eid) {
    coop::prop_act_request::Pending p;
    p.eid = eid;
    p.row = coop::prop_act_request::kFamily;
    p.target.Set(safe);
    std::memset(p.verb, 0, sizeof(p.verb));
    p.verb[0] = static_cast<char>(kOpSafe);
    p.verb[1] = static_cast<char>(std::wcslen(kOtherCode));
    for (size_t i = 0; kOtherCode[i]; ++i) p.verb[2 + i] = static_cast<char>(kOtherCode[i]);
    const bool ok = coop::prop_act_request::Ask(p, coop::net::PropActFamily::Touch);
    if (ok) coop::prop_act_kit::dev::NoteAsked();
    return ok;
}

const Step kVerbs[] = {
    {"carrot slice", L"prop_carrot_C", kTouch, false, Press::Call, 0, L"slice", nullptr, nullptr, false},
    {"spooky pumpkin take", L"prop_spookyPumpkin_C", kTouch, false, Press::Action, 4, nullptr, nullptr, nullptr, false},
    // The right code: the host's safe opens.
    {.what = "safe opened by its code", .cls = L"prop_safe_C", .family = kTouch, .commit = false, .press = Press::Custom, .action = 0,
     .fn = nullptr, .hold = nullptr, .holdCls = nullptr, .state = false, .custom = &TypeRight, .seed = &SeedCode, .ready = &ShowsCode,
     .holds = &Unlocked},
    // A code the host's safe does not hold: refused by the family's judge, the host's safe stays locked. With the red
    // prop_act_touch_proof_off the host opens it and the step says FAIL.
    {.what = "safe asked with a wrong code", .cls = L"prop_safe_C", .family = kTouch, .commit = false, .press = Press::Custom,
     .action = 0, .fn = nullptr, .hold = nullptr, .holdCls = nullptr, .state = false, .custom = &AskWrongCode, .seed = &SeedCode,
     .ready = &ShowsCode, .refused = true, .holds = &Locked},
    // The hack: no code, a hacksaw in the asker's hand.
    {.what = "safe hacked with a hacksaw", .cls = L"prop_safe_C", .family = kTouch, .commit = false, .press = Press::Call,
     .action = 0, .fn = L"opened", .hold = L"hacksaw", .holdCls = L"prop_hacksaw_C", .state = false, .holds = &Unlocked},
};

// A dirty jar whose origin enters water becomes a clean one on the host alone: the asker's copy must stand.
const Step kJarGate[] = {
    {"a dirty jar's wash", L"prop_dirtyjar_C", kTouch, false, Press::Call, 0, L"enterWaterOrigin", nullptr, nullptr, false},
};

const ArmRegistrar kArms[] = {
    ArmRegistrar(MakeArm("jargate", Kind::Gate, kJarGate)),
    ArmRegistrar(MakeArm("touch", Kind::Verbs, kVerbs)),
};

}  // namespace
}  // namespace coop::dev::prop_act_port_drill::detail
