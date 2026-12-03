// coop/props/prop_act_bucket_dip.cpp -- the dip family (8) of a water bucket; see coop/props/prop_act_bucket.h.
//
// A held sponge's left click traces to a bucket and calls its dipped(sponge, isDipped&) (prop_sponge.cpp:371-415). Above 10 cm of
// water: with soap in the bucket the soap drops by one (the sponge takes it), else the water drops by 2 cm and the bucket splashes
// (prop_bucket.cpp:899-940). The client's PRE on dipped cancels the call, sets its out-param false so the sponge's tail does not run,
// and asks the host with the branch the client's copy took. A grant replays the sponge's own left click under the latch: its trace,
// its nested dipped (let through, and noted as the replay's) and its tail (the power, the sound, the montage). The commit is 1 when
// that nested dipped ran. The host's judge reads its own bucket for the branch and the water, records the branch, and the commit
// applies the BP's target lines.

#include "coop/props/prop_act_bucket.h"

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/engine/engine_audio.h"
#include "ue_wrap/facts/function_row.h"

#include <cstring>

namespace coop::prop_act_bucket {
namespace {

UE_FACT_FN(kRowDipped, "prop_act_bucket", L"prop_bucket_C", L"dipped", Declared);
constexpr int kTagDipped = 0x50424430;   // "PBD0"
constexpr const char* kDead = "a client's sponge dipped in a water bucket runs on its own copy only, unasked, and the copies diverge";

constexpr float kDipMinHeight = 10.f;    // the BP's dipped does nothing at or below this
constexpr float kDipWater = 2.f;         // the water a dip takes: prop_bucket_C::dipped's own `height -= 2` (40000000 is 2.0; 4.0 would be 40800000)

// Set by the PRE when the nested dipped of the replay runs; the commit word.
bool g_dipRan = false;

R::ParamOffset g_outOff{L"isDipped"};

// The call's out-param: the sponge's tail runs on true, so a cancelled dip sets it false.
void SetDipped(const sg::Call& c, bool v) {
    const int32_t off = g_outOff.Of(c.function);
    uint8_t* const out = off >= 0 ? sg::OutParamPtr(c, off) : nullptr;
    if (out) *out = v ? 1 : 0;
}

// ---- the client's half ----

// The item's own tail after a dip, as its click runs it once the bucket's dipped answers true: wet (`power` 1) and the
// wade sound. The arm swing (its montage) is the click's alone and is not played here.
void WetLikeClick(void* sponge, void* local) {
    const int32_t off = R::FindPropertyOffset(R::ClassOf(sponge), L"power");
    if (off >= 0) {
        const float wet = 1.f;
        std::memcpy(static_cast<char*>(sponge) + off, &wet, sizeof(wet));
    }
    static ue_wrap::CachedObjRef s_wade;
    if (!s_wade.Alive()) s_wade.Set(R::FindObject(L"wade_cue", L"SoundCue"));
    if (s_wade.Alive()) ue_wrap::engine::PlaySound2D(local, s_wade.Raw(), 0.5f, 1.f, 0.f, false);
}

bool RunDip(void* bucket, void* local, const PF::Verb& verb) {
    uint8_t branch = 0;
    std::wstring name;
    void* sponge = nullptr;
    // The hold may have changed in the round trip: the replay is the stroke of the sponge the player holds now.
    if (!VerbByte(verb, branch) || branch > 1 || !ue_wrap::miner::ReadHold(local, name, sponge) || !sponge ||
        !IsClass(sponge, L"prop_sponge_C"))
        return false;
    g_dipRan = false;
    const bool ran = B::CallHandUseLmb(sponge, local);
    bool landed = ran;
    if (!g_dipRan && bucket && R::IsLive(bucket)) {
        // The click traces from the player's view as it is now, so a player who looked away from the bucket in the round trip
        // misses it and the dip the host granted never lands. The granted bucket's dipped is run itself, named as the item's
        // own click names it (a mop names no tool), and the item's tail follows when it dips.
        bool dipped = false;
        if (B::CallDipped(bucket, IsClass(sponge, L"prop_mop_C") ? nullptr : sponge, dipped) && dipped) {
            WetLikeClick(sponge, local);
            UE_LOGI("prop_act: this player's dip landed on its bucket without the click's trace (the view left it in the round "
                    "trip)");
            landed = true;
        }
    }
    if (g_dipRan && bucket && R::IsLive(bucket)) coop::bucket_sync::PinToHostRow(bucket);
    return landed;
}

uint8_t DipCommit(void*, const PF::Verb&) { return g_dipRan ? 1 : 0; }

// ---- the host's half ----

std::optional<Tally> Judge(N::Session& session, uint8_t slot, const N::PropActRequestPayload& req, void* bucket) {
    if (!InRoster(slot)) return Tally::FitFamilyArg;
    g_judged[slot] = Judged{};
    if (JudgeSkippedByRed(slot, "dip")) return std::nullopt;
    uint8_t branch = 0;
    B::Plain p;
    if (B::KindOf(bucket) != B::Kind::Plain || !VerbByte(req.verb, branch) || branch > 1) return Tally::FitFamilyArg;
    if (!B::ReadPlain(bucket, p)) return Tally::FitFamilyUnread;
    std::wstring cls;
    if (!HandHolds(session, slot, L"prop_sponge_C", cls)) return Tally::FitFamilyHand;
    if (!(p.height > kDipMinHeight) || (p.soap > 0) != (branch == 1)) return Tally::FitFamilyRule;
    if (!coop::prop_act_judge::TakeBudget(static_cast<uint8_t>(N::PropActFamily::BucketDip), slot)) return Tally::FitFamilyBudget;
    g_judged[slot] = Judged{true, req.family, branch, cls};
    return std::nullopt;
}

// A dip's commit of 1: the judge's condition read again on the host's copy, then the BP's target lines of the recorded branch.
std::optional<Tally> ApplyDip(uint8_t slot, void* bucket) {
    if (!InRoster(slot) || !g_judged[slot].valid || g_judged[slot].family != static_cast<uint8_t>(N::PropActFamily::BucketDip))
        return Tally::FitFamilyArg;
    const bool soapBranch = g_judged[slot].value == 1;
    if (ApplySkippedByRed(slot, "dip")) return std::nullopt;
    B::Plain p;
    if (!B::ReadPlain(bucket, p)) return FailedApply(slot, bucket, "dip", Tally::FitFamilyUnread);
    if (!(p.height > kDipMinHeight) || (p.soap > 0) != soapBranch) return FailedApply(slot, bucket, "dip", Tally::FitFamilyRule);
    if (soapBranch) {
        --p.soap;
        B::WritePlain(bucket, p.height, p.soap, p.alcoholP, p.alcohol, p.alcReady);
        B::CallUpd(bucket);
    } else {
        p.height -= kDipWater;
        B::WritePlain(bucket, p.height, p.soap, p.alcoholP, p.alcohol, p.alcReady);
        B::CallUpd(bucket);   // the BP's dip repaints the water it took; a copy here has no tick to do it
        B::CallDipEffect(bucket);
    }
    coop::bucket_sync::Note(coop::bucket_sync::Count::FamilyApplies);
    coop::bucket_sync::MarkDirty(bucket);
    if (soapBranch)
        UE_LOGI("prop_act: slot %u's dip took a soap from a water bucket (soap now %d)", static_cast<unsigned>(slot),
                static_cast<int>(p.soap));
    else
        UE_LOGI("prop_act: slot %u's dip took %.1f cm of a water bucket (water %.1f)", static_cast<unsigned>(slot),
                kDipWater, p.height);
    return std::nullopt;
}

// ---- the registry's entry ----

const PF::WatchDef kDipWatch[] = {{kRowDipped, kTagDipped, &PreDipped, "dip", kDead}};
const PF::Family kDip = {
    static_cast<uint8_t>(N::PropActFamily::BucketDip), "bucket dip", EL::ElementType::Prop, PF::Apply::AtCommit, kDipWatch, 1,
    &RunDip, &DipCommit, &Judge, nullptr, &ApplyDip, &NoteAborted, nullptr, nullptr, nullptr, kDipBudget};
const PF::Registrar kRegisterDip(kDip);

}  // namespace

sg::Verdict PreDipped(const sg::Call& c) {
    static R::ParamOffset sSponge{L"sponge"};
    N::Session* const s = RQ::internal::LinkedSession();
    if (!s) return sg::Verdict::Run;
    void* const bucket = c.object;
    if (s->role() == N::Role::Host) return RQ::internal::HostPre(bucket);
    if (RQ::internal::ReplayingTarget(bucket)) {   // the replay's own sponge stroke reached its bucket
        g_dipRan = true;
        return sg::Verdict::Run;
    }
    if (RQ::internal::ReplayInProgress()) {   // a replay never acts unasked on a second target: the sponge's tail does not run
        SetDipped(c, false);
        return sg::Verdict::Cancel;
    }
    EL::ElementId eid = EL::kInvalidId;
    if (B::KindOf(bucket) != B::Kind::Plain || !PF::SharedTarget(bucket, EL::ElementType::Prop, eid))
        return sg::Verdict::Run;
    B::Plain p;
    if (!B::ReadPlain(bucket, p)) {
        SetDipped(c, false);
        return CancelUnread("a bucket copy's members cannot be read");
    }
    if (!(p.height > kDipMinHeight)) return sg::Verdict::Run;   // the game's own refusal: nothing to dip into
    void* local = nullptr;
    void* held = nullptr;
    std::wstring name;
    if (const char* why = ReadClientHold(local, name, held)) {
        SetDipped(c, false);
        return CancelUnread(why);
    }
    // The call names the tool it dips -- except a mop's, which passes no object at all (prop_mop_C::playerHandUse_LMB's
    // `dipped` is called with NoObject). A call that names nothing is this player's held sponge-family item, so a mop's
    // dip is asked like a sponge's instead of running on its own copy unasked.
    if (void* const named = ParamObject(c, sSponge); named ? named != held : !IsClass(held, L"prop_sponge_C"))
        return sg::Verdict::Run;
    PF::Verb v;
    PutVerbByte(v, p.soap > 0 ? 1 : 0);
    // A second dip while this one waits on the host is the same press: the request lane's one open record refuses it and
    // AskFamily cancels it, so it neither runs here nor asks again.
    SetDipped(c, false);
    return AskFamily(*s, local, held, bucket, eid, N::PropActFamily::BucketDip, &v);
}

}  // namespace coop::prop_act_bucket
