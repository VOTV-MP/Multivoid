// coop/world/spill_intent_judge.cpp -- see coop/world/spill_intent_judge.h.

#include "coop/world/spill_intent_judge.h"
#include "coop/world/spill_decal_class.h"
#include "coop/world/spill_mark_bound.h"

#include "coop/net/protocol.h"

#include "ue_wrap/actors/grime_spill.h"

#include <cwchar>

namespace coop::spill_sync {

namespace GS = ue_wrap::grime_spill;

Kind KindOf(const std::wstring& cls) {
    if (_wcsnicmp(cls.c_str(), L"grime_poo", 9) == 0) return Kind::Poo;
    return _wcsnicmp(cls.c_str(), L"grime_blood", 11) == 0 ? Kind::Blood : Kind::Other;
}

IntentRuling JudgeIntent(int slot, const coop::net::SpillPayload& p, const std::wstring& cls, const ue_wrap::FVector& by) {
    IntentRuling r;
    const float dx = p.loc[0] - by.X, dy = p.loc[1] - by.Y, dz = p.loc[2] - by.Z;
    r.inReach = dx * dx + dy * dy + dz * dz <= kReachCm * kReachCm;
    if (!IsLaneClass(cls)) {   // the table is an allow-list for what a client names, a wipe too
        r.refusal = "an intent naming a decal class outside the lane's table";
        return r;
    }
    if (p.process == kGone) {   // the client wiped the host's spill away: the host's goes, and its end says so
        r.wipe = true;
        return r;
    }
    r.kind = KindOf(cls);
    if (r.kind != Kind::Other) {   // a client's marks come at the pace of a bleeding body's drops and a stride's steps, and a poo's splat needs a poo
        const MarkVerdict v = r.inReach ? JudgeMark(slot, r.kind == Kind::Poo, {p.loc[0], p.loc[1], p.loc[2]}) : MarkVerdict::Ok;
        if (v != MarkVerdict::Ok) {
            r.refusal = v == MarkVerdict::Rate ? "a mark intent past the slot's budget" : "a poo splat intent with no poo near it on the host";
            return r;
        }
    }
    void* const decalCls = DecalClassOf(cls);
    if (!r.inReach || !GS::IsDecalClass(decalCls))
        r.refusal = !r.inReach ? "an intent out of the slot's reach" : "an intent whose decal class is not loaded here and its table row did not load it";
    return r;
}

}  // namespace coop::spill_sync
