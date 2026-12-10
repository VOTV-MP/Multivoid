// coop/object_content/kinds/custom_picture_names.cpp -- see coop/object_content/kinds/custom_picture_names.h. Two halves: the
// picture NAMES of a piece (PictureState, PictureAsk: which file a piece shows), and the host's picture TABLE a client holds
// (PictureId: which id each (list, name) is).
//
// The names half:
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

#include "coop/content_policy/offer.h"     // NoteOffered
#include "coop/net/bulk/picture_encode.h"  // kEncodeMaxBytes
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

namespace coop::custom_picture_sync {
namespace {

namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace OI = ue_wrap::object_index;
namespace sg = ue_wrap::script_gate;
namespace EL = coop::element;
namespace RF = coop::requester_feedback;

UE_FACT_FN(kRowFrame, "custom_picture_sync", L"prop_picture_h_C", L"intComs_texturePickerApply", Declared);
UE_FACT_FN(kRowHeld, "custom_picture_sync", L"prop_poster_C", L"intComs_texturePickerApply", Declared);
UE_FACT_FN(kRowRug, "custom_picture_sync", L"prop_rug_c_C", L"intComs_texturePickerApply", Declared);
UE_FACT_FN(kRowFlag, "custom_picture_sync", L"prop_flag_C", L"intComs_texturePickerApply", Declared);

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

}  // namespace coop::custom_picture_sync

// ---- the host's picture table, as a client holds it (PictureId) ----
//
// A row says that the host shows the picture of `id` under `name` in `list`. The table is the client's map from what a piece
// names to what to ask for: it is filled by the host alone (a client's row is refused at the host's receive edge and at the
// dispatcher), holds at most kMaxRows rows, and goes at a world change. A row of a (list, name) held already replaces it, so
// a host that reloaded its files and re-sent the row moves the pieces to the new id. Two rows whose ids share their first 8
// bytes are never both held: the stream's key and the `mv_` name are those 8 bytes (SHEET D2, K8).

namespace coop::object_content::custom_picture {

namespace {
using coop::net::PictureIdPayload;

std::vector<names::Row> g_rows;   // game thread

wchar_t Lower(wchar_t c) { return c >= L'A' && c <= L'Z' ? static_cast<wchar_t>(c + (L'a' - L'A')) : c; }

bool SameName(const std::wstring& a, const std::wstring& b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i)
        if (Lower(a[i]) != Lower(b[i])) return false;
    return true;
}

bool EndsPng(const std::wstring& n) {
    static const wchar_t kExt[] = L".png";
    if (n.size() < 4) return false;
    for (size_t i = 0; i < 4; ++i)
        if (Lower(n[n.size() - 4 + i]) != kExt[i]) return false;
    return true;
}

names::Row* FindRow(names::List list, const std::wstring& name) {
    for (names::Row& r : g_rows)
        if (r.list == list && SameName(r.name, name)) return &r;
    return nullptr;
}
}  // namespace

namespace names {

bool Decode(const PictureIdPayload& p, Row& out) {
    if (p.list >= ue_wrap::main_gamemode_pictures::kListCount) return false;
    if (p.bytes == 0 || p.bytes > coop::net::bulk::kEncodeMaxBytes) return false;
    size_t len = 0;
    while (len < coop::net::kPictureNameMax && p.name[len] != 0) ++len;
    if (len == 0) return false;
    for (size_t i = len; i < coop::net::kPictureNameMax; ++i)
        if (p.name[i] != 0) return false;   // the padding is zero to the end: one spelling of a name
    std::wstring name;
    for (size_t i = 0; i < len; ++i) {
        const uint16_t c = p.name[i];
        if (c < 32 || c > 126 || c == L'\\' || c == L'/' || c == L':') return false;
        if (c == L'.' && i + 1 < len && p.name[i + 1] == L'.') return false;
        name.push_back(static_cast<wchar_t>(c));
    }
    if (!EndsPng(name)) return false;
    out.list = static_cast<List>(p.list);
    out.name = std::move(name);
    std::copy(p.id, p.id + kIdBytes, out.id.begin());
    out.bytes = p.bytes;
    return true;
}

Took Take(const Row& row, Id* replaced, ReferencedFn referenced, Id* evicted) {
    Row* const same = FindRow(row.list, row.name);
    // Another row's id may not share this id's first 8 bytes unless it is this id.
    for (const Row& other : g_rows) {
        if (&other == same) continue;
        if (other.id != row.id && PrefixOf(other.id) == PrefixOf(row.id)) return Took::Collides;
    }
    if (same) {
        if (same->id == row.id && same->bytes == row.bytes) return Took::Same;
        if (replaced) *replaced = same->id;
        same->id = row.id;
        same->bytes = row.bytes;
        return Took::Replaced;
    }
    if (g_rows.size() >= kMaxRows) {
        // A long session names more pictures than the table holds: the oldest row no piece references makes room.
        if (!referenced) return Took::Full;
        for (auto it = g_rows.begin(); it != g_rows.end(); ++it) {
            if (referenced(it->id)) continue;
            if (evicted) *evicted = it->id;
            g_rows.erase(it);
            g_rows.push_back(row);
            return Took::Evicted;
        }
        return Took::Full;
    }
    g_rows.push_back(row);
    return Took::Added;
}

bool Find(List list, const std::wstring& name, Row& out) {
    const Row* const r = FindRow(list, name);
    if (!r) return false;
    out = *r;
    return true;
}

bool FindByPrefix(List list, Key prefix, Row& out) {
    for (const Row& r : g_rows) {
        if (r.list != list || PrefixOf(r.id) != prefix) continue;
        out = r;
        return true;
    }
    return false;
}

bool ParseMvName(const std::wstring& name, Key& prefix) {
    if (name.size() != 19 || name.compare(0, 3, L"mv_") != 0) return false;
    Key value = 0;
    for (size_t i = 3; i < name.size(); ++i) {
        const wchar_t c = name[i];
        int digit = -1;
        if (c >= L'0' && c <= L'9') digit = c - L'0';
        else if (c >= L'a' && c <= L'f') digit = c - L'a' + 10;
        else if (c >= L'A' && c <= L'F') digit = c - L'A' + 10;
        if (digit < 0) return false;
        value = (value << 4) | static_cast<Key>(digit);
    }
    prefix = value;
    return true;
}

bool IdListed(const Id& id) {
    for (const Row& r : g_rows)
        if (r.id == id) return true;
    return false;
}

const std::vector<Row>& Rows() { return g_rows; }

size_t Count() { return g_rows.size(); }

void Clear() { g_rows.clear(); }

namespace {

PictureIdPayload SelfPayload(const char* name, uint8_t list, uint8_t idByte, uint32_t bytes = 1000) {
    PictureIdPayload p{};
    p.list = list;
    for (size_t i = 0; name[i] != 0 && i < coop::net::kPictureNameMax; ++i) p.name[i] = static_cast<uint8_t>(name[i]);
    p.id[0] = idByte;
    p.id[7] = 0x11;
    p.bytes = bytes;
    return p;
}

Id   g_selfFree{};                  // the one id the probe says no piece references
bool g_selfAllReferenced = false;   // true: the probe says every id is referenced

bool SelfFreeProbe(const Id& id) { return g_selfAllReferenced ? true : id != g_selfFree; }

}  // namespace

void SelfTest(const std::function<void(bool, const char*)>& check) {
    const std::vector<Row> saved = g_rows;
    g_rows.clear();
    Row r;
    check(Decode(SelfPayload("a.png", 0, 1), r) && r.name == L"a.png" && r.list == List::Posters && r.bytes == 1000,
          "a row of a name ending .png in a list of the seven is read");
    check(Decode(SelfPayload("Photo.PNG", 6, 1), r) && r.list == List::PicsT, "the extension is read without regard to case, and the seventh list is a list");
    check(!Decode(SelfPayload("a.png", 7, 1), r), "a list past the seventh is refused");
    check(!Decode(SelfPayload("", 0, 1), r), "a name of no units is refused");
    check(!Decode(SelfPayload("a.jpg", 0, 1), r) && !Decode(SelfPayload("a.png.txt", 0, 1), r), "a name not ending .png is refused");
    check(!Decode(SelfPayload("a\\b.png", 0, 1), r) && !Decode(SelfPayload("a/b.png", 0, 1), r) && !Decode(SelfPayload("c:a.png", 0, 1), r),
          "a name with a backslash, a slash or a colon is refused");
    check(!Decode(SelfPayload("a..png", 0, 1), r) && !Decode(SelfPayload("..a.png", 0, 1), r), "a name with two dots in a row is refused");
    check(!Decode(SelfPayload("a\tb.png", 0, 1), r), "a name with a control unit is refused");
    PictureIdPayload hole = SelfPayload("a.png", 0, 1);
    hole.name[20] = L'x';
    check(!Decode(hole, r), "a name with a unit after its padding began is refused: one spelling of a name");
    PictureIdPayload sixty = SelfPayload("", 0, 1);
    for (size_t i = 0; i < 56; ++i) sixty.name[i] = L'a';
    sixty.name[56] = L'.';
    sixty.name[57] = L'p';
    sixty.name[58] = L'n';
    sixty.name[59] = L'g';
    check(Decode(sixty, r) && r.name.size() == 60, "a name of all sixty units is read");
    check(!Decode(SelfPayload("a.png", 0, 1, 0), r) && !Decode(SelfPayload("a.png", 0, 1, 1900001), r) && Decode(SelfPayload("a.png", 0, 1, 1900000), r),
          "a size of 0 or over what the host sends is refused");

    Row a, b;
    Decode(SelfPayload("a.png", 0, 1), a);
    Decode(SelfPayload("b.png", 0, 2), b);
    check(Take(a) == Took::Added && Take(b) == Took::Added && Count() == 2, "two rows are held");
    check(Take(a) == Took::Same && Count() == 2, "the same row again changes nothing");
    Row a2 = a;
    a2.id[0] = 9;
    check(Take(a2) == Took::Replaced && Count() == 2 && Rows()[0].id[0] == 9, "a row of a held (list, name) with another id replaces it");
    Row shout;
    Decode(SelfPayload("A.PNG", 0, 9), shout);
    check(Take(shout) == Took::Same && Count() == 2, "a name is the same name without regard to case");
    Row other;
    Decode(SelfPayload("a.png", 1, 5), other);
    check(Take(other) == Took::Added && Count() == 3, "the same name in another list is another row");
    Row twin;
    Decode(SelfPayload("c.png", 0, 2), twin);   // b's first 8 bytes
    twin.id[31] = 7;
    check(Take(twin) == Took::Collides && Count() == 3, "a row whose id shares its first 8 bytes with another id is refused");
    Row sameId;
    Decode(SelfPayload("d.png", 0, 2), sameId);   // b's whole id under another name
    check(Take(sameId) == Took::Added && Count() == 4, "a row of an id held under another name is no collision");
    Row at;
    check(Find(List::Posters, L"B.png", at) && at.id[0] == 2 && !Find(List::Rugs, L"b.png", at), "a row is found by its list and its name");
    // A picture a client lists as `mv_<16 hex>` is the host's row by the first 8 bytes of its id.
    Key prefix = 0;
    check(ParseMvName(L"mv_0900000000000011", prefix) && prefix == PrefixOf(a2.id), "an mv_ name is 16 hex digits of an id's first 8 bytes");
    check(!ParseMvName(L"mv_01000000000000", prefix) && !ParseMvName(L"mv_010000000000001g", prefix) &&
              !ParseMvName(L"mx_0100000000000011", prefix) && !ParseMvName(L"a.png", prefix),
          "a name that is not mv_ and 16 hex digits is the client's own file");
    check(FindByPrefix(List::Posters, PrefixOf(a2.id), at) && at.name == L"a.png" && !FindByPrefix(List::Rugs, PrefixOf(a2.id), at) &&
              !FindByPrefix(List::Posters, 12345, at),
          "the host's name for an mv_ picture is found by the list and the prefix");
    g_rows.clear();
    for (size_t i = 0; i < kMaxRows; ++i) {
        Row f;
        Decode(SelfPayload("f.png", 0, 1), f);
        f.name = std::to_wstring(i) + L".png";
        f.id = Id{};
        f.id[0] = static_cast<uint8_t>(i);
        f.id[1] = static_cast<uint8_t>(i >> 8);
        f.id[2] = 0x55;
        if (Take(f) != Took::Added) {
            check(false, "the table holds kMaxRows rows");
            break;
        }
    }
    Row past;
    Decode(SelfPayload("past.png", 0, 1), past);
    past.id[2] = 0x66;
    Row replace = Rows()[3];
    replace.bytes += 1;
    check(Count() == kMaxRows && Take(past) == Took::Full && Take(replace) == Took::Replaced && Count() == kMaxRows,
          "a row past the cap is refused, and a row replacing one is not past it");
    // A full table makes room by dropping the oldest row no piece references; with every row referenced the new one is refused.
    const Id first = Rows()[0].id;
    g_selfFree = first;
    g_selfAllReferenced = false;
    Id dropped{};
    check(Take(past, nullptr, &SelfFreeProbe, &dropped) == Took::Evicted && dropped == first && Count() == kMaxRows &&
              !IdListed(first) && Rows().back().name == past.name,
          "a 257th row takes the place of the oldest row no piece references");
    Row past2;
    Decode(SelfPayload("past2.png", 0, 1), past2);
    past2.id[2] = 0x67;
    g_selfAllReferenced = true;
    check(Take(past2, nullptr, &SelfFreeProbe, &dropped) == Took::Full && Count() == kMaxRows,
          "with every row referenced the 257th is refused, and nothing is dropped");
    Clear();
    check(Count() == 0, "a world change empties the table");
    g_rows = saved;
}

}  // namespace names

// One row off the wire, on a client: shape, then the table's rules. A refusal is tallied; the rest is the lane's.
void OnPictureId(const PictureIdPayload& p) {
    names::Row row;
    if (!names::Decode(p, row)) {
        NoteRefusal(0, "a picture table row of a shape the rules refuse (its list, name or size)");
        return;
    }
    Id old{}, gone{};
    const names::Took took = names::Take(row, &old, &gate::References, &gone);
    // A picture the table no longer names is not wanted any more if it was waiting to be asked.
    if (took == names::Took::Replaced && old != row.id && !names::IdListed(old)) want::Withdraw(old);
    if (took == names::Took::Evicted && !names::IdListed(gone)) want::Withdraw(gone);
    switch (took) {
    case names::Took::Replaced:
    case names::Took::Evicted:
    case names::Took::Added:
        UE_LOGI("custom_picture: the host's table now holds '%ls' (list %u, %u bytes)", row.name.c_str(), static_cast<unsigned>(row.list),
                row.bytes);
        coop::content_policy::offer::NoteOffered(coop::content_policy::Kind::Pictures);
        want::Queue(row.id, row.bytes);   // asked for when the policy lets a fetch go
        break;
    case names::Took::Same: want::Reask(row.id); break;   // an ask not streaming yet may have been refused or lost: ask again
    case names::Took::Full: NoteRefusal(0, "a picture table row past the most a client holds, every one referenced by a piece"); break;
    case names::Took::Collides: NoteRefusal(0, "a picture table row whose id shares its first 8 bytes with another row's"); break;
    }
}

}  // namespace coop::object_content::custom_picture
