// coop/object_content/kinds/custom_picture_names.cpp -- see coop/object_content/kinds/custom_picture_names.h: the picture NAME of a
// piece (PictureState, PictureAsk: which file a piece shows). The host's picture table a client holds is custom_picture_rows.cpp.
//
// 0.9.0n. prop_picture_h_C (and _s, _t, _v, which inherit it): action 4 with lib's iscustom opens the gamemode's picker
// over the frame's size's pictures; intComs_texturePickerApply(texture, index, pickedfilename) sets `filename` and the
// texture; `upd` loads the custom picture of that `filename` (lib's get custom pic) onto `dynmat`. prop_poster_C: its RMB
// opens the picker over `posters`; the apply sets `filename` and runs setTex, which, `custom` set, finds `filename` in
// filenames_posters. prop_rug_c_C: the apply sets `filename` and runs setSkin, which finds it in the gamemode's `rugs`.
// prop_flag_C: its action opens the picker over the gamemode's `flags`; the apply sets `filename` and blanks the cloth,
// and setTex finds it in filenames_flags. Each saves `filename` in its record's strings. A client's pick is refused where the apply
// enters and asked of the host, as MTA's server judges a client's change and sends the value back when it cancels
// (reference/mtasa-blue/Server/mods/deathmatch/logic/CGame.cpp:2715-2790, Packet_CustomData); the judge is the project's
// own (a per-sender IntentQueue, IntentTarget::Resolve), as coop/props/prop_act_switch.

#include "coop/object_content/kinds/custom_picture.h"
#include "coop/object_content/kinds/custom_picture_names.h"
#include "custom_picture_detail.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"  // the picture drill's red arms
#include "coop/element/element.h"
#include "coop/element/intent_authority.h"
#include "coop/element/registry.h"
#include "coop/net/intent_queue.h"
#include "coop/net/net_clock.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/roster_ledger.h"  // PerSlotState
#include "coop/props/prop_record_claims.h"
#include "coop/requester_feedback/requester_feedback.h"
#include "coop/text/utf8_codec.h"   // FromUtf8Strict: the hint
#include "l10n/l10n.h"
#include "ue_wrap/actors/picture_pieces.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/facts/function_row.h"
#include "ue_wrap/world/votv_lib.h"   // AddHint

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <map>
#include <string>
#include <vector>

namespace coop::object_content::custom_picture {
namespace {

namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace OI = ue_wrap::object_index;
namespace sg = ue_wrap::script_gate;
namespace EL = coop::element;
namespace RF = coop::requester_feedback;

UE_FACT_FN(kRowFrame, "object_content.custom_picture", L"prop_picture_h_C", L"intComs_texturePickerApply", Declared);
UE_FACT_FN(kRowHeld, "object_content.custom_picture", L"prop_poster_C", L"intComs_texturePickerApply", Declared);
UE_FACT_FN(kRowRug, "object_content.custom_picture", L"prop_rug_c_C", L"intComs_texturePickerApply", Declared);
UE_FACT_FN(kRowFlag, "object_content.custom_picture", L"prop_flag_C", L"intComs_texturePickerApply", Declared);

struct Kind {
    const ue_wrap::facts::Function* row;
    const wchar_t* cls;    // the kind's base class: its descendants are the kind too
    const wchar_t* paint;  // the piece's own function that shows its `filename`
    const char*    name;
};
const Kind kKinds[] = {
    {&kRowFrame, L"prop_picture_h_C", L"upd", "frame"},
    {&kRowHeld, L"prop_poster_C", L"setTex", "held poster"},
    {&kRowRug, L"prop_rug_c_C", L"setSkin", "held rug"},
    {&kRowFlag, L"prop_flag_C", L"setTex", "flag"},
};
constexpr size_t kKindCount = sizeof(kKinds) / sizeof(kKinds[0]);
constexpr int kTagBase = 0x43505300;  // 'CPS' + the kind's index

// The lane's reach: the use trace's length, mainPlayer's armLength (200 by default), as the switch lane's. The authority adds
// the piece's bounds and its allowance for a puppet's pose lagging its sender.
constexpr float kReachUU = 200.f;
// A pick is a click in a picker, so an honest sender's rate is far under the bound: past it an ask waits in the queue.
constexpr N::IntentBudget kBudget{4.0f, 4.0f};
constexpr size_t   kMaxPending   = 8;
constexpr uint64_t kRefusalSayMs = 10000;
constexpr size_t   kMaxHeld      = 1024;  // names held for copies not bound yet; a joiner is sent one per named prop

N::Session* g_session = nullptr;
bool g_watched = false;
bool g_settled = false;
void* g_applying = nullptr;  // the piece whose name this lane is writing: its own apply passes
Counts g_counts;
uint64_t g_noAskSayMs = 0;

// The picture drill's reds (developer knobs, off): the client runs its pick and asks nothing; the host sends no name on
// after a client's pick landed; the host does not claim the record field; the host does not measure the sender's reach.
bool AskOff() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::picture_ask_off);
    return s;
}
bool PublishOff() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::picture_publish_off);
    return s;
}
bool ClaimOff() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::picture_claim_off);
    return s;
}
bool ReachOff() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::picture_reach_off);
    return s;
}

bool IsHost() { return g_session && g_session->running() && g_session->role() == N::Role::Host; }
bool IsClient() { return g_session && g_session->running() && g_session->role() == N::Role::Client; }

void* g_bases[kKindCount] = {};
void RefreshBases() {
    static uint64_t s_set = ~0ull, s_unlist = ~0ull;
    const uint64_t set = OI::ClassSetVersion(), unlist = OI::ClassUnlistVersion();
    if (set == s_set && unlist == s_unlist) return;
    s_set = set;
    s_unlist = unlist;
    for (size_t i = 0; i < kKindCount; ++i) g_bases[i] = OI::ClassByName(kKinds[i].cls);
}

// The kind of a live piece, or -1 for one that takes no custom picture.
int KindOf(void* obj) {
    if (!obj || !R::IsLive(obj)) return -1;
    RefreshBases();
    void* const cls = R::ClassOf(obj);
    for (size_t i = 0; i < kKindCount; ++i)
        if (g_bases[i] && R::IsDescendantOfAny(cls, &g_bases[i], 1)) return static_cast<int>(i);
    return -1;
}

R::InstanceOffset s_filename(L"filename");

R::FName* NameField(void* obj) {
    const int32_t off = obj ? s_filename.Of(obj) : -1;
    return off >= 0 ? reinterpret_cast<R::FName*>(static_cast<char*>(obj) + off) : nullptr;
}

bool ReadName(void* obj, std::wstring& out) {
    const R::FName* const n = NameField(obj);
    if (!n) return false;
    out = R::ToString(*n);
    if (out == L"None") out.clear();
    return true;
}

// The piece's name written and painted with its own function, this lane's hand on it. True when the paint ran.
bool Apply(void* obj, int kind, const std::wstring& name) {
    R::FName* const n = NameField(obj);
    if (!n) return false;
    *n = ue_wrap::fname_utils::StringToFName(name.empty() ? std::wstring(L"None") : name);
    void* const fn = R::FindDispatchFunctionCached(R::ClassOf(obj), kKinds[kind].paint);
    g_applying = obj;
    const bool ran = fn && R::CallFunction(obj, fn, nullptr);
    g_applying = nullptr;
    return ran;
}

uint32_t EidOf(void* obj) {
    const EL::ElementId eid = EL::Registry::Get().EidForActor(obj);
    return eid == EL::kInvalidId ? 0u : static_cast<uint32_t>(eid);
}

void* Resolve(const N::CustomPicturePayload& p) {
    return EL::LiveActorOfType(static_cast<EL::ElementId>(p.eid), EL::ElementType::Prop);
}

bool PutName(N::CustomPicturePayload& p, const std::wstring& name) {
    if (name.size() > N::kPictureNameMax) return false;
    p.len = static_cast<uint8_t>(name.size());
    for (size_t i = 0; i < name.size(); ++i) {
        if (name[i] < 32 || name[i] > 126) return false;
        p.name[i] = static_cast<uint16_t>(name[i]);
    }
    return true;
}

std::wstring TakeName(const N::CustomPicturePayload& p) {
    std::wstring s;
    for (uint8_t i = 0; i < p.len; ++i) s.push_back(static_cast<wchar_t>(p.name[i]));
    return s;
}

// The piece's name and wire address. False when the host could not name it.
bool Address(void* obj, N::CustomPicturePayload& p) {
    p.eid = EidOf(obj);
    return p.eid != 0;
}

// HOST: the piece's name to one slot, or every client at -1.
bool SendState(void* obj, int slot) {
    N::CustomPicturePayload p{};
    std::wstring name;
    if (!g_session || !g_session->connected() || !Address(obj, p) || !ReadName(obj, name) || !PutName(p, name))
        return false;
    return slot >= 0 ? g_session->SendReliableToSlot(static_cast<uint8_t>(slot), N::ReliableKind::PictureState, &p, sizeof(p))
                     : g_session->SendReliable(N::ReliableKind::PictureState, &p, sizeof(p));
}

// HOST: a pick landed on the host's own piece: its name goes to every client.
void Publish(void* obj) {
    ++g_counts.landed;
    coop::object_content::custom_picture::host::OnPick(obj);   // its picture is read and announced first
    if (!PublishOff()) SendState(obj, -1);
}

// ---- the pick ----------------------------------------------------------------------------------------------------------

// What a client's pick names to the host. A picture the client lists as `mv_<16 hex>` is the host's own, asked for by the host's
// name for it; a picture of the client's own folder is never asked: the host has no such file, and sending one is another lane's
// work (the client's upload, F1). A pick that names no picture (the clear) is the host's to take.
enum class Pick : uint8_t { Host, Own, Gone };

Pick TranslatePick(void* piece, std::wstring& name) {
    namespace CPN = coop::object_content::custom_picture;
    if (name.empty()) return Pick::Host;
    coop::object_content::Key prefix = 0;
    if (!CPN::names::ParseMvName(name, prefix)) return Pick::Own;
    ue_wrap::picture_pieces::Piece kind = ue_wrap::picture_pieces::Piece::Poster;
    CPN::names::List list = CPN::names::List::Posters;
    CPN::names::Row row;
    if (!ue_wrap::picture_pieces::PieceOf(piece, kind) || !ue_wrap::picture_pieces::ListOf(piece, kind, list) ||
        !CPN::names::FindByPrefix(list, prefix, row))
        return Pick::Gone;   // a picture the host no longer offers: nothing to ask for
    name = row.name;
    return Pick::Host;
}

uint64_t g_notSharedSayMs = 0;

void SayNotShared(Pick why) {
    if (N::NowMs() < g_notSharedSayMs) return;
    g_notSharedSayMs = N::NowMs() + kRefusalSayMs;
    if (why == Pick::Own) {
        const char* const line = l10n::T("Your own pictures are not shared: pick one from the host's.");
        std::wstring text;
        void* const local = coop::players::Registry::Get().Local();
        if (local && coop::text::FromUtf8Strict(line, std::strlen(line), &text)) ue_wrap::votv_lib::AddHint(text, 1, local);
        UE_LOGI("custom_picture: CLIENT picked a picture of its own folder -- refused here (only the host's pictures are shared)");
    } else {
        UE_LOGW("custom_picture: CLIENT picked a picture the host no longer offers -- refused here");
    }
}

// The pick's own entry. CLIENT: refused here and asked of the host. HOST: runs; its end is OnApplyPost.
sg::Verdict OnApplyPre(const sg::Call& c) {
    if (!IsClient() || !c.object || c.object == g_applying || AskOff()) return sg::Verdict::Run;
    const int kind = KindOf(c.object);
    if (kind < 0) return sg::Verdict::Run;
    const int32_t off = R::FindParamOffset(c.function, L"pickedfilename");
    N::CustomPicturePayload p{};
    std::wstring name = off >= 0 ? R::ToString(*reinterpret_cast<const R::FName*>(c.locals + off)) : std::wstring();
    if (name == L"None") name.clear();
    const Pick pick = TranslatePick(c.object, name);
    if (pick != Pick::Host) {
        if (pick == Pick::Own && g_drillArmed) ++g_counts.ownRefused;
        SayNotShared(pick);
        return sg::Verdict::Cancel;   // never applied here, never asked of the host
    }
    const bool named = off >= 0 && Address(c.object, p) && PutName(p, name);
    const bool ok = named && g_session->SendReliable(N::ReliableKind::PictureAsk, &p, sizeof(p));
    if (ok) ++g_counts.asked;
    if (ok) {
        UE_LOGI("custom_picture: CLIENT picked '%ls' for %s eid %u -- asked of the host", name.c_str(), kKinds[kind].name, p.eid);
    } else if (N::NowMs() >= g_noAskSayMs) {
        g_noAskSayMs = N::NowMs() + kRefusalSayMs;
        UE_LOGW("custom_picture: CLIENT a pick on a %s the host does not name, or a name it cannot carry -- refused here",
                kKinds[kind].name);
    }
    return sg::Verdict::Cancel;
}

void OnApplyPost(const sg::Call& c) {
    if (!IsHost() || !c.object || c.object == g_applying) return;
    const int kind = KindOf(c.object);
    if (kind < 0) return;
    std::wstring name;
    ReadName(c.object, name);
    UE_LOGI("custom_picture: HOST picked '%ls' for its %s", name.c_str(), kKinds[kind].name);
    Publish(c.object);
}

// ---- the client's names ------------------------------------------------------------------------------------------------

// CLIENT: the host's name on this copy. False when no copy of the piece is here to take it.
bool TakeState(const N::CustomPicturePayload& p) {
    void* const obj = Resolve(p);
    const int kind = KindOf(obj);
    std::wstring have;
    if (kind < 0 || !ReadName(obj, have)) return false;
    const std::wstring name = TakeName(p);
    if (have == name) return true;
    const bool ran = Apply(obj, kind, name);
    ++g_counts.shown;
    UE_LOGI("custom_picture: CLIENT %s eid %u shows '%ls' (was '%ls', painted=%d)", kKinds[kind].name, p.eid, name.c_str(),
            have.c_str(), ran ? 1 : 0);
    return true;
}

std::map<uint32_t, N::CustomPicturePayload> g_held;
uint32_t HeldKey(const N::CustomPicturePayload& p) { return p.eid; }

// ---- the host's judge --------------------------------------------------------------------------------------------------

enum class Why : uint8_t { Dead, QueueFull, NoPiece, NotPictured, OutOfReach, NoTarget, NotRun, NotShared };

const char* WhyName(Why w) {
    switch (w) {
    case Why::Dead:        return "the sender is dead";
    case Why::QueueFull:   return "the sender's queue is full";
    case Why::NoPiece:     return "no live piece answers to the element id";
    case Why::NotPictured: return "the piece takes no custom picture";
    case Why::OutOfReach:  return "the piece is out of the sender's reach";
    case Why::NoTarget:    return "the piece's place does not read, so its reach cannot be measured";
    case Why::NotRun:      return "the piece's own paint left its name as it was";
    case Why::NotShared:   return "the name is not a picture the host shows";
    }
    return "?";
}

struct Slot {
    N::IntentQueue<N::CustomPicturePayload> queue;
    uint64_t nextSayMs = 0;     // a refusal is said once per kRefusalSayMs
    bool     waitSaid = false;  // a wait for the body, said once a streak
};
coop::roster_ledger::PerSlotState<Slot> g_slots;

// A refusal: counted, said once per slot per kRefusalSayMs, and answered with the host's name wherever the piece resolves,
// which is what the asker's copy shows (its own pick never ran). It also hears use_deny for the reasons it could not foresee
// (OutOfReach, NoTarget, NotRun), and for none of Dead, QueueFull, NoPiece and NotPictured, which a flood, a death or a stale
// copy explain.
void RefuseAsk(uint8_t slot, const N::CustomPicturePayload& p, Why why) {
    ++g_counts.refused;
    Slot& sl = g_slots[slot];
    const uint64_t now = N::NowMs();
    if (now >= sl.nextSayMs) {
        sl.nextSayMs = now + kRefusalSayMs;
        UE_LOGW("custom_picture: HOST slot %u's pick for eid %u refused -- %s (#%u this session)", static_cast<unsigned>(slot),
                p.eid, WhyName(why), g_counts.refused);
    }
    void* const obj = Resolve(p);
    const int kind = KindOf(obj);
    if (kind >= 0 && SendState(obj, slot)) ++g_counts.answered;
    if (why == Why::OutOfReach || why == Why::NoTarget || why == Why::NotRun) RF::Deny(*g_session, slot);
}

// False keeps the ask at its sender's queue head: the host has no body for the sender yet, or the feedback seams are not
// standing, so the pick waits rather than being lost. Everything else is run or refused, and consumed.
bool Execute(N::Session& s, uint8_t slot, const N::CustomPicturePayload& p) {
    if (coop::players::Registry::Get().LifeOf(slot) == coop::players::PuppetLife::Dead) {
        RefuseAsk(slot, p, Why::Dead);
        return true;
    }
    const EL::IntentSubject subject =
        EL::IntentTarget::ForClientIntent(s, slot, kReachUU).Resolve(static_cast<EL::ElementId>(p.eid), EL::ElementType::Prop);
    if (subject.outcome == EL::IntentOutcome::NoBody || !RF::Ready()) {
        Slot& sl = g_slots[slot];
        if (!sl.waitSaid) {
            sl.waitSaid = true;
            UE_LOGI("custom_picture: HOST slot %u's picks wait: %s", static_cast<unsigned>(slot),
                    RF::Ready() ? "the host has no body for it yet" : "the feedback seams are not standing yet");
        }
        return false;
    }
    if (subject.outcome == EL::IntentOutcome::NoRow || subject.outcome == EL::IntentOutcome::StaleDead ||
        subject.outcome == EL::IntentOutcome::WrongType) {
        RefuseAsk(slot, p, Why::NoPiece);
        return true;
    }
    const int kind = KindOf(subject.actor);
    if (kind < 0) {
        RefuseAsk(slot, p, Why::NotPictured);
        return true;
    }
    if (!subject && !(ReachOff() && subject.outcome == EL::IntentOutcome::OutOfReach)) {
        RefuseAsk(slot, p, subject.outcome == EL::IntentOutcome::NoTarget ? Why::NoTarget : Why::OutOfReach);
        return true;
    }
    const std::wstring want = TakeName(p);
    // A client names only what the host shows (an announced row), or none: the host never takes a client's value on the strength of
    // the client's UI (MTA's server keeps a whitelist of what a client may change, CGame.cpp:2740-2750). A refused name makes no FName.
    ue_wrap::picture_pieces::Piece shown = ue_wrap::picture_pieces::Piece::Poster;
    coop::object_content::custom_picture::names::List shownList = coop::object_content::custom_picture::names::List::Posters;
    if (!want.empty() && !(ue_wrap::picture_pieces::PieceOf(subject.actor, shown) &&
                           ue_wrap::picture_pieces::ListOf(subject.actor, shown, shownList) &&
                           coop::object_content::custom_picture::host::IsAnnounced(shownList, want))) {
        RefuseAsk(slot, p, Why::NotShared);
        return true;
    }
    std::wstring have;
    {
        RF::Scope scope(slot, 0);  // the paint's own hints and sounds, if any, are the asker's
        Apply(subject.actor, kind, want);
    }
    if (!ReadName(subject.actor, have) || have != want) {
        RefuseAsk(slot, p, Why::NotRun);
        return true;
    }
    ++g_counts.taken;
    UE_LOGI("custom_picture: HOST slot %u picked '%ls' for %s eid %u", static_cast<unsigned>(slot), want.c_str(),
            kKinds[kind].name, p.eid);
    Publish(subject.actor);
    return true;
}

void SettleWatches() {
    if (!g_watched || g_settled) return;
    sg::ResolvePendingNames();
    for (size_t i = 0; i < kKindCount; ++i)
        if (!sg::NameWatchSettled(*kKinds[i].row, kTagBase + static_cast<int>(i))) return;
    g_settled = true;
    int live = 0;
    for (size_t i = 0; i < kKindCount; ++i) {
        if (sg::NameWatchLive(*kKinds[i].row, kTagBase + static_cast<int>(i))) ++live;
        else UE_LOGE("custom_picture: the watch on the %s's picker apply is dead -- its pick stays on its picker's machine",
                     kKinds[i].name);
    }
    UE_LOGI("custom_picture: %d of %zu picker watches are live (frame, held poster, held rug, flag)", live,
            kKindCount);
}

}  // namespace

void Install(N::Session* session) {
    g_session = session;
    if (g_watched) return;
    g_watched = true;
    // The name rides each kind's save record too, at strings[1][0] (its getData, after Aprop_C's own groups): the lane owns
    // it, so a client's record intent never writes it on the host.
    for (size_t i = 0; i < kKindCount && !ClaimOff(); ++i)
        coop::prop_record_claims::DeclareFieldsOwnedElsewhere(kKinds[i].cls, {{ue_wrap::save_record::RecordGroup::Strings, 1, 0, 1}});
    for (size_t i = 0; i < kKindCount; ++i)
        if (!sg::WatchName(*kKinds[i].row, kTagBase + static_cast<int>(i), &OnApplyPre, &OnApplyPost))
            UE_LOGE("custom_picture: the watch on the %s's picker apply was refused -- its pick stays on its picker's machine",
                    kKinds[i].name);
}

void Tick() {
    SettleWatches();
    if (!IsHost()) return;
    for (uint8_t slot = 1; slot < N::kMaxPeers; ++slot) {
        Slot& sl = g_slots[slot];
        sl.queue.Serve(kBudget, N::NowMs, [&](const N::CustomPicturePayload& p) {
            if (!Execute(*g_session, slot, p)) return N::Served::Wait;  // a wait runs nothing: no token spent
            sl.waitSaid = false;
            return N::Served::Done;
        });
    }
}

void OnAsk(int senderSlot, const N::CustomPicturePayload& p) {
    if (!IsHost() || senderSlot <= 0 || senderSlot >= static_cast<int>(N::kMaxPeers)) return;
    ++g_counts.received;
    N::CustomPicturePayload copy = p;
    if (!g_slots[senderSlot].queue.Push(std::move(copy), kMaxPending))
        RefuseAsk(static_cast<uint8_t>(senderSlot), p, Why::QueueFull);
}

void OnState(const N::CustomPicturePayload& p) {
    if (!IsClient()) return;
    if (TakeState(p)) {
        g_held.erase(HeldKey(p));  // a name taken is newer than any held for the piece
        return;
    }
    if (g_held.size() >= kMaxHeld && !g_held.count(HeldKey(p))) {
        UE_LOGW("custom_picture: CLIENT %zu names are held for copies not bound -- eid %u's is dropped", kMaxHeld, p.eid);
        return;
    }
    g_held[HeldKey(p)] = p;
}

void OnBound(uint32_t eid, void* actor) {
    if (!IsClient() || !actor) return;
    N::CustomPicturePayload key{};
    key.eid = eid;
    const auto it = g_held.find(HeldKey(key));
    if (it == g_held.end()) return;
    const N::CustomPicturePayload p = it->second;
    if (TakeState(p)) g_held.erase(HeldKey(p));
}

void OnClientWorldReady() { g_held.clear(); }

void HeldReferenced(IdSet& into) {
    for (const auto& kv : g_held) names::IdsNamed(TakeName(kv.second), into);
}

void SelfTestHeld(const std::function<void(bool, const char*)>& check) {
    const std::map<uint32_t, N::CustomPicturePayload> saved = g_held;
    g_held.clear();
    names::Clear();
    for (size_t i = 0; i < names::kMaxRows; ++i) {
        names::Row r;
        r.list = names::List::Posters;
        r.name = std::to_wstring(i) + L".png";
        r.id[0] = static_cast<uint8_t>(i);
        r.id[1] = static_cast<uint8_t>(i >> 8);
        r.id[2] = 0x58;
        r.bytes = 10;
        names::Take(r);
    }
    N::CustomPicturePayload held{};
    held.eid = 9;
    held.len = 5;
    const wchar_t kZero[] = L"0.png";
    for (size_t i = 0; i < 5; ++i) held.name[i] = static_cast<uint16_t>(kZero[i]);
    g_held[HeldKey(held)] = held;
    IdSet used;
    HeldReferenced(used);
    check(used.size() == 1, "a name held for a copy not bound yet references the row of that name");
    names::Row past, past2;
    past.list = past2.list = names::List::Posters;
    past.name = L"past.png";
    past2.name = L"past2.png";
    past.id[2] = 0x59;
    past2.id[2] = 0x5A;
    past.bytes = past2.bytes = 10;
    Id gone{};
    check(names::Take(past, nullptr, &Referenced, &gone) == names::Took::Evicted && gone[0] == 1 && gone[1] == 0,
          "a full table keeps the row a held name references: the next oldest goes");
    g_held.clear();
    check(names::Take(past2, nullptr, &Referenced, &gone) == names::Took::Evicted && gone[0] == 0 && gone[1] == 0,
          "with nothing held the oldest unreferenced row is the first");
    names::Clear();
    g_held = saved;
}

void OnDisconnect() {
    if (g_counts.asked || g_counts.taken || g_counts.refused || g_counts.shown)
        UE_LOGI("custom_picture: session end -- client asks %u, shown %u; host picks taken %u, refused %u, landed %u",
                g_counts.asked, g_counts.shown, g_counts.taken, g_counts.refused, g_counts.landed);
    g_held.clear();
    g_applying = nullptr;
    g_counts = Counts{};
}

Counts Read() {
    Counts c = g_counts;
    c.held = static_cast<uint32_t>(g_held.size());
    return c;
}

}  // namespace coop::object_content::custom_picture
