// coop/interactables/atv_wash.cpp -- see coop/interactables/atv_wash.h for the design.

#include "coop/interactables/atv_wash.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/element/intent_authority.h"
#include "coop/interactables/atv_sync.h"
#include "coop/interactables/atv_sync_internal.h"  // the row's expressed baseline, reseeded after a wash here
#include "coop/interactables/washer_reach.h"
#include "coop/net/intent_bucket.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/net/wire_key_util.h"
#include "coop/player/hand_item.h"
#include "coop/session/net_pump.h"  // IsInAnnouncedWorld
#include "ue_wrap/core/hot_path_guard.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/devices/atv.h"
#include "ue_wrap/devices/atv_condition.h"
#include "ue_wrap/engine/world_identity.h"
#include "ue_wrap/facts/function_row.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <map>
#include <string>

namespace coop::atv_wash {
namespace {

namespace AC = ue_wrap::atv_condition;
namespace HI = coop::hand_item;
namespace sg = ue_wrap::script_gate;

UE_FACT_FN(kRowCleanSponge, "atv_wash", L"ATV_C", L"cleanSponge", Declared);
constexpr int kTagWash = 0x41545753;  // 'ATWS'

// The condition block's own dirt step (atv_condition_sync, kDirtEps): a smaller fall would show on no other copy.
constexpr float kSendStep = 0.01f;
// A sponge's reach is the look-at trace's 200; twice that, as the ATV's other asks use. A washer's drop lands where it
// flies (coop/interactables/washer_reach.h).
constexpr float kSpongeReachUU = 400.0f;
constexpr const wchar_t* kSpongeCls = L"prop_sponge_C";
constexpr const wchar_t* kSprayCls = L"prop_waterShooter_C";
// One message is at least a kSendStep, so a spray held on an ATV sends a few a second.
constexpr coop::net::IntentBudget kBudget{30.0f, 30.0f};

std::atomic<coop::net::Session*> g_session{nullptr};
bool g_watchAsked = false;
void* g_washing = nullptr;   // the ATV whose cleanSponge body runs, and its dirt before it; the body runs no watched body
float g_before = 0.f;
std::map<std::wstring, float> g_owed;  // by ATV: the falls not yet sent; read through Owed()
uint32_t g_owedGen = 0;
coop::net::IntentBucket g_buckets[coop::net::kMaxPeers];
uint32_t g_sent = 0, g_applied = 0, g_handed = 0, g_refused = 0;

// The wash drill's red arms.
enum class Red : uint8_t { Off, Send, Judge, Host };
Red RedArm() {
    static const Red red = [] {
        const std::string v = coop::config::ResolveEnum(::coop::config_registry::rows::atv_wash_red);
        return v == "send" ? Red::Send : v == "judge" ? Red::Judge : v == "host" ? Red::Host : Red::Off;
    }();
    return red;
}

bool ReadDirt(void* atv, float& dirt) {
    AC::Snapshot s;
    if ((!AC::Resolved() && !AC::Resolve()) || !AC::Read(atv, s)) return false;
    dirt = s.bodyDirt;
    return true;
}

// A fall not yet sent is this world's: a new world's ATVs owe nothing of the last one's.
std::map<std::wstring, float>& Owed() {
    const uint32_t gen = ue_wrap::world_identity::Generation();
    if (gen != g_owedGen) {
        g_owed.clear();
        g_owedGen = gen;
    }
    return g_owed;
}

bool Send(coop::net::Session& s, int slot, const std::wstring& key, float fall, uint8_t what = coop::net::kAtvWashFall) {
    coop::net::AtvWashPayload p{};
    coop::net::WireKeyFromString(key, p.key);
    p.fall = fall;
    p.what = what;
    return slot == 0 ? s.SendReliable(coop::net::ReliableKind::AtvWash, &p, sizeof(p))
                     : s.SendReliableToSlot(slot, coop::net::ReliableKind::AtvWash, &p, sizeof(p));
}

// Writes `dirt` into this machine's copy and repaints it; the row's expressed baseline is seeded again from it.
bool SetDirt(void* atv, const std::wstring& key, float dirt) {
    AC::Snapshot s;
    if ((!AC::Resolved() && !AC::Resolve()) || !AC::Read(atv, s)) return false;
    s.bodyDirt = dirt;
    if (!AC::WriteAccumulators(atv, s)) return false;
    AC::CallVerb(atv, AC::Verb::UpdDirt);
    if (auto* e = coop::atv_sync::FindEntryMutable(key)) e->condExpressedSeeded = false;
    return true;
}

// Lowers this machine's copy, the syncer's: its block carries the result.
bool Lower(void* atv, const std::wstring& key, float fall, float& left) {
    if (!ReadDirt(atv, left)) return false;
    left = (std::max)(0.f, left - fall);
    return SetDirt(atv, key, left);
}

// HOST: a wash of slot `slot` was refused after its own copy lost the dirt: the dirt the host's copy holds goes back to it.
// Not to the ATV's syncer, whose own copy is the one that counts.
void TellDirt(coop::net::Session& s, int slot, const std::wstring& key) {
    coop::atv_sync::TableView view{};
    float dirt = 0.f;
    if (!coop::atv_sync::ReadTable(key, view) || !view.actor || view.syncerSlot == slot || !ReadDirt(view.actor, dirt)) return;
    if (!Send(s, slot, key, dirt, coop::net::kAtvWashDirt))
        UE_LOGW("atv_wash: slot %d's refused wash of '%ls' could not be answered", slot, key.c_str());
}

// CLIENT: the dirt the host holds for an ATV whose wash it refused.
void TakeHostDirt(const std::wstring& key, float dirt) {
    coop::atv_sync::TableView view{};
    if (!std::isfinite(dirt) || dirt < 0.f || dirt > 1.f) return;
    if (!coop::atv_sync::ReadTable(key, view) || !view.actor || coop::atv_sync::OwnsTick(view.actor)) return;
    if (SetDirt(view.actor, key, dirt)) UE_LOGI("atv_wash: the host refused a wash of '%ls' -- dirt back to %.2f", key.c_str(), dirt);
}

sg::Verdict OnPre(const sg::Call& call) {
    g_washing = nullptr;
    coop::net::Session* const s = g_session.load(std::memory_order_acquire);
    if (!s || !s->connected() || !call.object) return sg::Verdict::Run;
    if (s->role() == coop::net::Role::Client && coop::washer_reach::IsHostsDrop(call)) return sg::Verdict::Cancel;
    if (ReadDirt(call.object, g_before)) g_washing = call.object;
    return sg::Verdict::Run;
}

void OnPost(const sg::Call& call) {
    if (!g_washing || call.object != g_washing) return;
    g_washing = nullptr;
    coop::net::Session* const s = g_session.load(std::memory_order_acquire);
    float now = 0.f;
    if (!s || !s->connected() || !ReadDirt(call.object, now)) return;
    if (now >= g_before) return;
    const bool host = s->role() == coop::net::Role::Host;
    if (RedArm() == (host ? Red::Host : Red::Send)) return;
    if (!host && !coop::net_pump::IsInAnnouncedWorld(call.object)) return;  // a client's own load; the host announces none
    if (coop::atv_sync::OwnsTick(call.object)) return;  // this machine syncs it: its block carries the fall
    const std::wstring key = ue_wrap::atv::GetKeyString(call.object);
    if (!coop::atv_sync::AnnounceableAtvKey(key)) return;
    int to = 0;
    if (host) {
        coop::atv_sync::TableView view{};
        if (!coop::atv_sync::ReadTable(key, view) || view.syncerSlot == 0) return;
        to = view.syncerSlot;
    }
    float& owed = Owed()[key];
    owed += g_before - now;
    if (owed < kSendStep && now > 0.f) return;
    if (!Send(*s, to, key, (std::min)(owed, 1.f))) return;  // kept, and sent with the next fall
    owed = 0.f;
    if (++g_sent == 1) UE_LOGI("atv_wash: this player washes '%ls' -- %s", key.c_str(), to ? "its syncer is told" : "the host is asked");
}

}  // namespace

void Install(coop::net::Session* session) {
    g_session.store(session, std::memory_order_release);
    if (g_watchAsked) return;
    g_watchAsked = true;
    if (!sg::WatchName(kRowCleanSponge, kTagWash, &OnPre, &OnPost))
        UE_LOGE("atv_wash: the watch on ATV_C::cleanSponge was refused -- a wash of an ATV another machine syncs is not carried");
}

void OnWash(coop::net::Session& session, const coop::net::AtvWashPayload& payload, uint8_t senderSlot) {
    UE_ASSERT_GAME_THREAD("atv_wash::OnWash");
    const bool host = session.role() == coop::net::Role::Host;
    if (host ? senderSlot < 1 || senderSlot >= coop::net::kMaxPeers : senderSlot != 0) return;
    if (host && !session.IsSlotWorldReady(senderSlot)) return;
    const std::wstring key = coop::net::StringFromWireKey(payload.key);
    if (!host && payload.what == coop::net::kAtvWashDirt) return TakeHostDirt(key, payload.fall);
    const char* why = nullptr;
    bool judged = false;   // HOST: the ask got past its shape and its pace, to be judged
    float left = 0.f;
    coop::element::IntentSubject subject{};
    coop::atv_sync::TableView view{};
    if (!std::isfinite(payload.fall) || payload.fall <= 0.f || payload.fall > 1.f) {
        why = "malformed";
    } else if (host && !g_buckets[senderSlot].Take(kBudget, coop::atv_sync::NowMs())) {
        why = "paced";
    } else if (!coop::atv_sync::ReadTable(key, view) || !view.actor) {
        why = "no live ATV by that key";
    } else if (host) {
        judged = true;
        coop::hand_item::ApplyOwedNow(session, senderSlot);  // the hand the wash was made with
        const bool sponge = HI::HeldClassIsA(senderSlot, kSpongeCls);
        const bool spray = !sponge && HI::HeldClassIsA(senderSlot, kSprayCls);
        if (!sponge && !spray && RedArm() != Red::Judge)
            why = "nothing in hand that washes";
        else if (!(subject = coop::element::IntentTarget::ForClientIntent(
                                 session, senderSlot, spray ? coop::washer_reach::kDropReachCm : kSpongeReachUU)
                                 .Authorize(view.actor)))
            why = coop::element::OutcomeName(subject.outcome);
        else if (view.syncerSlot == senderSlot)
            why = "the sender syncs the ATV: its own block carries the wash";
        else if (view.syncerSlot != 0) {
            if (Send(session, view.syncerSlot, key, payload.fall)) {
                if (++g_handed == 1)
                    UE_LOGI("atv_wash: slot %u's wash of '%ls' handed to its syncer, slot %u", static_cast<unsigned>(senderSlot),
                            key.c_str(), static_cast<unsigned>(view.syncerSlot));
                return;
            }
            why = "its syncer could not be told";
        }
    } else if (!coop::atv_sync::OwnsTick(view.actor)) {
        why = "this machine no longer syncs the ATV";
    }
    if (!why && !Lower(view.actor, key, payload.fall, left)) why = "the ATV's condition does not read or write";
    if (why) {
        if (judged) TellDirt(session, senderSlot, key);
        const uint32_t n = ++g_refused;
        if ((n & (n - 1)) == 0)
            UE_LOGI("atv_wash: DENY slot=%u '%ls' -- %s (%.0f uu of %.0f, #%u)", static_cast<unsigned>(senderSlot), key.c_str(), why,
                    subject.distUU, subject.reachUU, n);
        return;
    }
    if (++g_applied == 1 || left <= 0.f)
        UE_LOGI("atv_wash: slot %u's wash of '%ls' applied here, dirt now %.2f (%.0f uu of %.0f)", static_cast<unsigned>(senderSlot),
                key.c_str(), left, subject.distUU, subject.reachUU);
}

void OnDisconnect() {
    if (g_sent || g_applied || g_handed || g_refused)
        UE_LOGI("atv_wash: session end -- sent=%u applied=%u handed=%u refused=%u", g_sent, g_applied, g_handed, g_refused);
    g_sent = g_applied = g_handed = g_refused = 0;
    g_owed.clear();
    g_washing = nullptr;
    for (auto& b : g_buckets) b.Reset();
}

}  // namespace coop::atv_wash
