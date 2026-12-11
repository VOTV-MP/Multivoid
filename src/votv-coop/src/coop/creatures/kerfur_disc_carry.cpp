// coop/creatures/kerfur_disc_carry.cpp -- see coop/creatures/kerfur_disc_carry.h.

#include "coop/creatures/kerfur_disc_carry.h"

#include "coop/props/prop_record_wire.h"

#include "ue_wrap/actors/floppy_disc.h"
#include "ue_wrap/actors/kerfur.h"
#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"

namespace coop::kerfur_disc_carry {
namespace {

namespace HC  = coop::hand_carry;
namespace K   = ue_wrap::kerfur;
namespace OI  = ue_wrap::object_index;
namespace PR  = ue_wrap::prop;
namespace R   = ue_wrap::reflection;
namespace SR  = ue_wrap::save_record;
namespace prw = coop::props::prop_record_wire;

constexpr const wchar_t* kDiscClass   = L"prop_floppyDisc_C";
constexpr const wchar_t* kDiscWhClass = L"prop_floppyDisc_Wh_C";

// The game's own two class casts (get_reports, kerfurOmega.cpp:1869-1882): a disc of the floppy family that is not Wh.
// A class not loaded here can have no instance, so an unresolved class answers no.
bool IsCarriedDiscClass(void* cls) {
    void* disc = OI::ClassByName(kDiscClass);
    if (!cls || !disc || !PR::WalksToBase(cls, disc)) return false;
    void* wh = OI::ClassByName(kDiscWhClass);
    return !(wh && PR::WalksToBase(cls, wh));
}

// The disc's rule for a tail's class, run by the hand carry after the class resolves: a floppy disc, and leaf values a
// game disc can hold.
HC::TailVerdict DiscAllow(void* cls, const SR::SaveRecord& tail, const char** why) {
    void* disc = OI::ClassByName(kDiscClass);
    if (!disc || !PR::WalksToBase(cls, disc)) {
        if (why) *why = "tail class is no floppy disc";
        return HC::TailVerdict::Malformed;
    }
    int32_t maxReadWrites = 0;
    if (!ue_wrap::floppy_disc::ReadDefaultReadWrites(cls, maxReadWrites)) {
        if (why) *why = "the disc class default is not read yet";
        return HC::TailVerdict::Unavailable;
    }
    if (!ue_wrap::floppy_disc::DiscLeafOk(tail, maxReadWrites, why)) return HC::TailVerdict::Malformed;
    return HC::TailVerdict::Ok;
}

}  // namespace

std::optional<HC::Capture> CaptureHeld() {
    void* held = HC::LocalHeld();
    if (!held || !R::IsLive(held) || !IsCarriedDiscClass(R::ClassOf(held))) return std::nullopt;
    std::optional<HC::Capture> c = HC::CaptureHeld(held);
    if (!c) {
        UE_LOGW("kerfur_disc_carry[client]: the held disc %p (%ls) has no record the host would take -- get_reports "
                "goes without it", held, R::ClassNameOf(held).c_str());
        return std::nullopt;
    }
    UE_LOGI("kerfur_disc_carry[client]: get_reports carries the held disc %ls '%ls' (%zu record bytes)",
            c->pledge.cls.c_str(), c->pledge.name.c_str(), prw::RecordBytes(c->record));
    return c;
}

HC::TailVerdict JudgeTail(const SR::SaveRecord& tail, uint8_t slot, uint64_t arrivalMs, const char** why) {
    return HC::JudgeTail(tail, slot, arrivalMs, &DiscAllow, why);
}

Gate ReadGate(void* omega) {
    bool has = false, animation = false, remote = false, server = false;
    // An unreadable gate is a closed one: the span cannot be shown to hold.
    if (!K::ReadHasFloppy(omega, has)) return Gate::Busy;
    if (has) return Gate::HasDisc;
    if (!K::ReadAnimation(omega, animation) || !K::ReadRemoteControl(omega, remote) ||
        !K::ReadServerValid(omega, server))
        return Gate::Busy;
    return (animation || remote || server) ? Gate::Busy : Gate::Open;
}

}  // namespace coop::kerfur_disc_carry
