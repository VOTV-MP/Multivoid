// coop/player/hand_carry.cpp -- see coop/player/hand_carry.h.

#include "coop/player/hand_carry.h"

#include "coop/player/hand_history.h"
#include "coop/player/hand_item.h"
#include "coop/net/net_stats.h"
#include "coop/net/protocol.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/props/prop_echo_suppress.h"
#include "coop/props/prop_record_wire.h"

#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/class_resolve.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_mainplayer.h"

namespace coop::hand_carry {
namespace {

namespace E   = ue_wrap::engine;
namespace PR  = ue_wrap::prop;
namespace R   = ue_wrap::reflection;
namespace SR  = ue_wrap::save_record;
namespace prw = coop::props::prop_record_wire;

uint32_t g_carries = 0;     // spans that built a copy
uint32_t g_published = 0;   // PropSpawn and PropDestroy messages accepted inside them

// The two broadcast kinds a published copy would travel as, as the session counted them accepted
// (net_stats::AddReliableSent, at Session::SendReliable and SendReliableToSlot).
uint32_t PublishedNow() {
    return coop::net::net_stats::ReliableSent(static_cast<uint16_t>(coop::net::ReliableKind::PropSpawn)) +
           coop::net::net_stats::ReliableSent(static_cast<uint16_t>(coop::net::ReliableKind::PropDestroy));
}

void* HeldBy(void* player) {
    E::MainPlayerGrabState gs{};
    return (player && E::ReadMainPlayerGrabState(player, gs)) ? gs.holdingActor : nullptr;
}

}  // namespace

void* LocalHeld() { return HeldBy(coop::players::Registry::Get().Local()); }

std::optional<Capture> CaptureHeld(void* held) {
    if (!held || !R::IsLive(held)) return std::nullopt;
    Capture c;
    c.pledge.cls = R::ClassNameOf(held);
    if (!SR::CaptureOwnRecord(held, c.record) || !SR::RecordName(c.record, c.pledge.name) ||
        !prw::PutNameOk(c.record) || prw::RecordBytes(c.record) > prw::kMaxRecordBytes)
        return std::nullopt;
    c.pledge.actor.Set(held);
    return c;
}

bool OnConsumed(const Pledge& pledge) {
    void* held = LocalHeld();
    if (!pledge.actor.Is(held)) {
        UE_LOGW("hand_carry[client]: consume-miss -- the host's verb took the held item %ls '%ls' this press "
                "pledged, but the hand now holds %ls: that is kept", pledge.cls.c_str(), pledge.name.c_str(),
                held && R::IsLive(held) ? R::ClassNameOf(held).c_str() : L"nothing");
        return false;
    }
    if (!E::DestroyActor(held)) {
        UE_LOGW("hand_carry[client]: the destroy of the pledged item %ls '%ls' did not run", pledge.cls.c_str(),
                pledge.name.c_str());
        return false;
    }
    UE_LOGI("hand_carry[client]: consumed -- the host's verb took the held item %ls '%ls'; it is destroyed here",
            pledge.cls.c_str(), pledge.name.c_str());
    return true;
}

TailVerdict JudgeTail(const SR::SaveRecord& tail, uint8_t slot, uint64_t arrivalMs, AllowFn allow, const char** why) {
    if (!prw::PutNameOk(tail)) {
        if (why) *why = "tail name missing or past its bound";
        return TailVerdict::Malformed;
    }
    void* cls = tail.className.empty() ? nullptr
                 : ue_wrap::class_resolve::ResolveClass(tail.className.c_str(), ue_wrap::prop::PropFamily(),
                                                        ue_wrap::class_resolve::Load::LookupOnly).cls;
    if (!cls) {
        if (why) *why = "tail class is not loaded here";
        return tail.className.empty() ? TailVerdict::Malformed : TailVerdict::Unavailable;
    }
    if (allow) {
        const TailVerdict verdict = allow(cls, tail, why);
        if (verdict != TailVerdict::Ok) return verdict;
    }
    if (!coop::hand_history::HeldWithin(slot, tail.className.c_str(), kHandLagMs, arrivalMs)) {
        if (why) *why = "the hand lane does not show that item";
        return TailVerdict::Unavailable;
    }
    return TailVerdict::Ok;
}

HandScope::HandScope(uint8_t slot, const SR::SaveRecord& record) : slot_(slot) {
    sentBefore_ = PublishedNow();
    coop::RemotePlayer* rp = coop::players::Registry::Get().Puppet(slot);
    puppet_ = (rp && rp->valid() && rp->HasPose()) ? rp->GetActor() : nullptr;
    std::wstring name;
    void* cls = ue_wrap::class_resolve::ResolveClass(record.className.c_str(), ue_wrap::prop::PropFamily(),
                                                    ue_wrap::class_resolve::Load::LookupOnly).cls;
    ue_wrap::FVector loc{};
    if (!puppet_ || !cls || !SR::RecordName(record, name) || !E::TryGetActorLocation(puppet_, loc)) {
        UE_LOGW("hand_carry[host]: slot %u's held item has no puppet to stand in the hand of, or no class or name "
                "to build from -- not carried", static_cast<unsigned>(slot));
        return;
    }
    // The copy is built as the hand-item mirror is: the begin inside the mirror-spawn scope, the name before Init, the
    // marks before the finish. It also carries the destroy's mark at once, which holds for its life, so the verb's own
    // destroy is not published either.
    const ue_wrap::FRotator rot{};
    void* actor = nullptr;
    {
        coop::prop_echo_suppress::ScopedMirrorSpawn mirrorScope;
        actor = E::BeginDeferredSpawn(cls, loc, rot);
    }
    if (!actor) {
        UE_LOGW("hand_carry[host]: the begin of slot %u's held item %ls failed -- not carried",
                static_cast<unsigned>(slot), record.className.c_str());
        return;
    }
    coop::prop_echo_suppress::MarkMirrorSpawn(actor);
    coop::prop_echo_suppress::MarkIncomingDestroy(actor);
    // Collision off between the begin and the finish: a collider reports its overlaps as it registers, inside the finish, and a copy born at
    // the puppet must not fire a box it stands in (a hole's) before the verb the host runs. MakeDisplay turns physics off after it.
    if (!E::SetActorEnableCollision(actor, false)) {
        UE_LOGW("hand_carry[host]: the collision of slot %u's held item copy %ls could not be turned off before its finish -- the begun actor is "
                "destroyed, silently to the peers, and the span is closed unpublished", static_cast<unsigned>(slot), record.className.c_str());
        E::DestroyActor(actor);
        return;
    }
    // The name only, before Init, as the hand-item mirror stamps it.
    if (!PR::WritePropName(actor, ue_wrap::fname_utils::StringToFName(name))) {
        UE_LOGW("hand_carry[host]: the name of slot %u's held item %ls did not stamp -- the begun actor is destroyed, "
                "silently to the peers", static_cast<unsigned>(slot), record.className.c_str());
        E::DestroyActor(actor);
        return;
    }
    if (!E::FinishDeferredSpawn(actor, loc, rot)) {
        UE_LOGW("hand_carry[host]: the finish of slot %u's held item %ls failed -- the begun actor is destroyed, "
                "silently to the peers", static_cast<unsigned>(slot), record.className.c_str());
        E::DestroyActor(actor);
        return;
    }
    coop::hand_item::MakeDisplay(actor);
    copy_.Set(actor);
    // The record goes onto the finished actor: its own loadData, the leaf half the game keeps, resolved from the
    // classes the host holds (a client's name never makes it load). The prop's loadData turns its physics back on, so
    // the copy is made a display again after it. A class with no leaf record (a paper) has nothing to apply: its
    // record is the base's, which the spawn row above carried, and ApplyRecord refuses such a class.
    const bool applied = SR::HasBaseRecordOnly(R::ClassOf(actor)) || SR::ApplyRecord(actor, record, SR::ClassLoad::LookupOnly);
    coop::hand_item::MakeDisplay(actor);
    if (!applied) {
        UE_LOGW("hand_carry[host]: the record of slot %u's held item %ls did not apply -- not carried",
                static_cast<unsigned>(slot), record.className.c_str());
        return;   // the destructor destroys the copy
    }
    E::MainPlayerGrabState gs{};
    if (!E::ReadMainPlayerGrabState(puppet_, gs) || !E::WriteMainPlayerHoldingActor(puppet_, actor)) {
        UE_LOGW("hand_carry[host]: slot %u's puppet took no item in its hand -- not carried",
                static_cast<unsigned>(slot));
        return;
    }
    previous_ = gs.holdingActor;
    wrote_ = true;
    ok_ = true;
    UE_LOGI("hand_carry[host]: slot %u's held item %ls '%ls' %p stands in its puppet's hand for the verb "
            "(local to this host, never published)", static_cast<unsigned>(slot), record.className.c_str(),
            name.c_str(), actor);
}

HandScope::~HandScope() { Close(); }

void HandScope::Close() {
    if (closed_) return;
    closed_ = true;
    if (wrote_) E::WriteMainPlayerHoldingActor(puppet_, previous_);
    if (void* alive = copy_.Get()) {
        E::DestroyActor(alive);
        if (ok_)
            UE_LOGI("hand_carry[host]: slot %u's held item copy %p outlived the verb (it refused the item) -- "
                    "destroyed here, silently to the peers", static_cast<unsigned>(slot_), alive);
    }
    published_ = PublishedNow() - sentBefore_;
    if (ok_) {
        ++g_carries;
        g_published += published_;
        UE_LOGI("hand_carry[host]: slot %u's span closed -- the session accepted %u PropSpawn/PropDestroy inside it",
                static_cast<unsigned>(slot_), published_);
    }
}

bool HandScope::Consumed() const { return ok_ && !copy_.Alive(); }

uint32_t Carries() { return g_carries; }
uint32_t PublishedInCarries() { return g_published; }

}  // namespace coop::hand_carry
