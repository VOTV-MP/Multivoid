// coop/dev/prop_act_port_drill_touch.cpp -- the Touch family's arm of the ported families' drill (coop/dev/prop_act_port_drill):
// presses on props of no state family, each judged at the host's run; and a safe's opening by its typed code, by a wrong one and by
// a hacksaw. See coop/props/prop_act_touch.

#include "prop_act_port_drill_detail.h"

#include "coop/net/protocol.h"

#include "ue_wrap/core/field_io.h"
#include "ue_wrap/core/reflection.h"

namespace coop::dev::prop_act_port_drill::detail {
namespace {

namespace R   = ue_wrap::reflection;
namespace FIO = ue_wrap::field_io;
namespace RV  = coop::rig_verdict;

constexpr uint8_t kTouch = static_cast<uint8_t>(coop::net::PropActFamily::Touch);
constexpr const wchar_t* kCode = L"48271950";        // the code of the host's safes
constexpr const wchar_t* kOtherCode = L"05917284";   // a code the host's safes do not hold

bool SetPassword(void* safe, const wchar_t* code) {
    const int32_t off = safe ? R::FindPropertyOffset(R::ClassOf(safe), L"password") : -1;
    return off >= 0 && FIO::WriteFStringField(safe, off, code);
}
// HOST: the safe's own code is the one the asker is to type.
void SeedCode(void* safe) {
    if (!SetPassword(safe, kCode)) Finish(RV::Outcome::Invalid, "the host could not set a safe's code");
}
bool Locked(void* safe) {
    int32_t off = -1;
    uint8_t mask = 0;
    return safe && R::FindBoolProperty(R::ClassOf(safe), L"locked", off, mask) && off >= 0 &&
           (static_cast<const uint8_t*>(safe)[off] & mask) != 0;
}
bool Unlocked(void* safe) { return safe && !Locked(safe); }

// The asker types `code` at its copy's door as the safe's own screen does: the door holds it in `pass` and runs its checkPass. The
// copy's own code is set to the same, so the copy's own entry accepts it and runs the safe's `opened`, whatever the host's code is:
// the host's copy is what judges the ask that carries it.
bool Type(void* safe, const wchar_t* code) {
    const int32_t doorOff = safe ? R::FindPropertyOffset(R::ClassOf(safe), L"doorObj") : -1;
    void* const door = doorOff >= 0 ? *reinterpret_cast<void* const*>(static_cast<const char*>(safe) + doorOff) : nullptr;
    const int32_t passOff = door && R::IsLive(door) ? R::FindPropertyOffset(R::ClassOf(door), L"pass") : -1;
    return passOff >= 0 && SetPassword(safe, code) && FIO::WriteFStringField(door, passOff, code) && CallNoArgs(door, L"checkPass");
}
bool TypeRight(void* safe, uint32_t) { return Type(safe, kCode); }
bool TypeWrong(void* safe, uint32_t) { return Type(safe, kOtherCode); }

const Step kVerbs[] = {
    {"carrot slice", L"prop_carrot_C", kTouch, false, Press::Call, 0, L"slice", nullptr, nullptr, false},
    {"spooky pumpkin take", L"prop_spookyPumpkin_C", kTouch, false, Press::Action, 4, nullptr, nullptr, nullptr, false},
    // The right code: the host's safe opens.
    {.what = "safe opened by its code", .cls = L"prop_safe_C", .family = kTouch, .commit = false, .press = Press::Custom, .action = 0,
     .fn = nullptr, .hold = nullptr, .holdCls = nullptr, .state = false, .custom = &TypeRight, .seed = &SeedCode, .holds = &Unlocked},
    // A code the host's safe does not hold, which the asker's own copy accepted: refused, the host's safe stays locked.
    {.what = "safe opened by a wrong code", .cls = L"prop_safe_C", .family = kTouch, .commit = false, .press = Press::Custom,
     .action = 0, .fn = nullptr, .hold = nullptr, .holdCls = nullptr, .state = false, .custom = &TypeWrong, .seed = &SeedCode,
     .refused = true, .holds = &Locked},
    // The hack: no code, a hacksaw in the asker's hand.
    {.what = "safe hacked with a hacksaw", .cls = L"prop_safe_C", .family = kTouch, .commit = false, .press = Press::Call,
     .action = 0, .fn = L"opened", .hold = L"hacksaw", .holdCls = L"prop_hacksaw_C", .state = false, .holds = &Unlocked},
};

const ArmRegistrar kArms[] = {
    ArmRegistrar(MakeArm("touch", Kind::Verbs, kVerbs)),
};

}  // namespace
}  // namespace coop::dev::prop_act_port_drill::detail
