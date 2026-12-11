// coop/object_content/kinds/custom_picture_names.cpp -- see coop/object_content/kinds/custom_picture_names.h: the picture NAME of a
// piece (which file a piece shows) as a prop_act state family. The host's picture table a client holds is custom_picture_rows.cpp.
//
// 0.9.0n. prop_picture_h_C (and _s, _t, _v), prop_poster_C, prop_rug_c_C and prop_flag_C: the gamemode's picker calls the piece's
// intComs_texturePickerApply(texture, index, pickedfilename), which sets `filename` and paints it (a frame's `upd`, a poster's and a
// flag's `setTex`, a rug's `setSkin`, each finding `filename` in its list); each saves `filename` in its record's strings.
//
// The name is state kind 18 of PropActFamily::PictureName, the host's: a client's pick is cancelled where the apply enters and asked
// of the host (op 1 and the first 8 bytes of the picture's id, or op 2 to clear); the host judges it, writes and paints its piece,
// and the paint's POST tells every client. A joiner takes each name in the join snapshot, a copy born with a name at the birth
// drain, a copy not bound yet holds it. MTA's server judges a client's change and sends the value back when it cancels
// (CGame.cpp:2715-2790); its add packet carries the data with the entity (CEntityAddPacket.cpp:178-181), where a copy born from a
// record has the class default until the family's first state; it applies an allowed change at once, this waits a round trip
// for the host's row.

#include "coop/object_content/kinds/custom_picture.h"
#include "coop/object_content/kinds/custom_picture_names.h"
#include "custom_picture_detail.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"  // the picture drill's claim red
#include "coop/element/element.h"
#include "coop/element/registry.h"
#include "coop/net/net_clock.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/props/prop_act_families.h"
#include "coop/props/prop_act_request.h"
#include "coop/props/prop_act_run.h"
#include "coop/props/prop_act_state.h"
#include "coop/props/prop_record_claims.h"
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

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <optional>
#include <string>
#include <vector>

namespace coop::object_content::custom_picture {
namespace {

namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace OI = ue_wrap::object_index;
namespace sg = ue_wrap::script_gate;
namespace EL = coop::element;
namespace PF = coop::prop_act_families;
namespace RQ = coop::prop_act_request;
namespace RU = coop::prop_act_run;
namespace PP = ue_wrap::picture_pieces;
using coop::prop_act_host::Tally;

UE_FACT_FN(kRowFrame, "object_content.custom_picture", L"prop_picture_h_C", L"intComs_texturePickerApply", Declared);
UE_FACT_FN(kRowHeld, "object_content.custom_picture", L"prop_poster_C", L"intComs_texturePickerApply", Declared);
UE_FACT_FN(kRowRug, "object_content.custom_picture", L"prop_rug_c_C", L"intComs_texturePickerApply", Declared);
UE_FACT_FN(kRowFlag, "object_content.custom_picture", L"prop_flag_C", L"intComs_texturePickerApply", Declared);

struct Kind {
    const wchar_t* cls;    // the kind's base class: its descendants are the kind too
    const wchar_t* paint;  // the piece's own function that shows its `filename`
    const char*    name;
};
const Kind kKinds[] = {
    {L"prop_picture_h_C", L"upd", "frame"},
    {L"prop_poster_C", L"setTex", "held poster"},
    {L"prop_rug_c_C", L"setSkin", "held rug"},
    {L"prop_flag_C", L"setTex", "flag"},
};
constexpr size_t kKindCount = sizeof(kKinds) / sizeof(kKinds[0]);
constexpr int kTagBase = 0x43505300;  // 'CPS' + the kind's index

const wchar_t* const kClasses[] = {L"prop_picture_h_C", L"prop_poster_C", L"prop_rug_c_C", L"prop_flag_C", nullptr};
constexpr uint8_t  kStateKind    = 18;
constexpr uint8_t  kOpShow       = 1;   // the request's op, in verb[0]: show the host picture whose id starts verb[1..8]
constexpr uint8_t  kOpClear      = 2;   // show none
constexpr size_t   kPrefixBytes  = 8;
constexpr uint64_t kRefusalSayMs = 10000;

constexpr const char* kDead = "a client's pick of a picture runs on its own copy only, unasked, and the copies diverge";

N::Session* g_session = nullptr;
bool g_installed = false;
void* g_applying = nullptr;  // the piece whose name this lane is writing: its own apply passes
Counts g_counts;
uint64_t g_notSharedSayMs = 0;

// The drill's red (a developer knob, off): the host does not claim the record field.
bool ClaimOff() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::picture_claim_off);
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

// ---- the state: the piece's `filename` as printable ASCII, 0 to kPictureNameMax bytes ----

bool Carries(const std::wstring& name) {
    if (name.size() > N::kPictureNameMax) return false;
    for (const wchar_t ch : name)
        if (ch < 32 || ch > 126) return false;
    return true;
}

std::wstring NameOfBytes(const uint8_t* bytes, uint16_t len) {
    std::wstring s;
    for (uint16_t i = 0; i < len; ++i) s.push_back(static_cast<wchar_t>(bytes[i]));
    return s;
}

// A name that cannot cross (a file name off the host's own folder with a non-ASCII or a long name) reads as none: the clients show
// the class default, never the previous picture, and the host's own file stays on the host.
bool ReadState(void* prop, uint8_t* buf, uint8_t& len) {
    std::wstring name;
    if (!ReadName(prop, name)) return false;
    len = 0;
    if (!Carries(name)) return true;
    for (const wchar_t ch : name) buf[len++] = static_cast<uint8_t>(ch);
    return true;
}

bool ValidState(const uint8_t* buf, uint8_t len) {
    if (len > N::kPictureNameMax) return false;
    for (uint8_t i = 0; i < len; ++i)
        if (buf[i] < 0x20 || buf[i] > 0x7E) return false;
    return true;
}

// CLIENT: the host's name on this copy. EXACT and IDEMPOTENT (a refused ask's resend repeats it): a copy already PAINTED under the
// name is left alone, `filename` alone being no proof (a poster's or a flag's loadData sets it without a paint). Otherwise the name is
// written and painted. The write succeeded when the gate holds the name (its PRE indexes the piece under it before it decides, so a
// paint it cancelled, the picture not held yet, counts: gate::OnLanded repaints when the bytes land) or when the paint ran; a paint
// that reached neither puts the previous name back and returns false, so the engine holds the state.
bool WriteState(void* prop, const uint8_t* buf, uint8_t len, bool) {
    const int kind = KindOf(prop);
    R::FName* const field = NameField(prop);
    if (kind < 0 || !field) return false;
    const std::wstring name = NameOfBytes(buf, len);
    std::wstring painted;
    if (gate::NameOf(prop, painted) && painted == name) {
        UE_LOGI("custom_picture: CLIENT %s eid %u already painted under '%ls'", kKinds[kind].name, EidOf(prop), name.c_str());
        return true;
    }
    const R::FName previous = *field;
    std::wstring was;
    ReadName(prop, was);
    const bool ran = Apply(prop, kind, name);
    if (!ran && !(gate::NameOf(prop, painted) && painted == name)) {
        *field = previous;
        UE_LOGI("custom_picture: CLIENT %s eid %u paint did not reach the gate; held for the engine's retry", kKinds[kind].name,
                EidOf(prop));
        return false;
    }
    ++g_counts.shown;
    UE_LOGI("custom_picture: CLIENT %s eid %u shows '%ls' (was '%ls')", kKinds[kind].name, EidOf(prop), name.c_str(), was.c_str());
    return true;
}

void HeldName(const uint8_t* bytes, uint16_t len, void* ctx) { names::IdsNamed(NameOfBytes(bytes, len), *static_cast<IdSet*>(ctx)); }

// ---- the verb: op 1 and the picture id's first 8 bytes in id order, or op 2 ----

// verb[1..8] is id[0..7], the order PrefixOf reads them in: the client writes it and the host reads it through these two.
void PrefixToVerb(Key prefix, char* out) {
    for (size_t i = 0; i < kPrefixBytes; ++i) out[i] = static_cast<char>((prefix >> (8 * (kPrefixBytes - 1 - i))) & 0xFF);
}

Key PrefixOfVerb(const char* in) {
    Key k = 0;
    for (size_t i = 0; i < kPrefixBytes; ++i) k = (k << 8) | static_cast<uint8_t>(in[i]);
    return k;
}

// What a client's pick names to the host. A picture the client lists as `mv_<16 hex>` is the host's own, asked for by its id's
// prefix; a picture of the client's own folder is never asked: the host has no such file, and sending one is another lane's work
// (the client's upload, F1). A pick that names no picture (the clear) is the host's to take.
enum class Pick : uint8_t { Host, Own, Gone };

Pick TranslatePick(void* piece, const std::wstring& name, Key& prefix, bool& clear) {
    namespace CPN = coop::object_content::custom_picture;
    clear = name.empty();
    prefix = 0;
    if (clear) return Pick::Host;
    if (!CPN::names::ParseMvName(name, prefix)) return Pick::Own;
    PP::Piece kind = PP::Piece::Poster;
    CPN::names::List list = CPN::names::List::Posters;
    CPN::names::Row row;
    if (!PP::PieceOf(piece, kind) || !PP::ListOf(piece, kind, list) || !CPN::names::FindByPrefix(list, prefix, row))
        return Pick::Gone;   // a picture the host no longer offers: nothing to ask for
    return Pick::Host;
}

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

// The pick's own entry. CLIENT: refused here and asked of the host. HOST: runs; its end is OnApplyPost. A copy the host does not
// own is the game's own (prop_act_chest's PRE does the same), and the family's red (RU::PreOff) lets the pick run here unasked.
sg::Verdict OnApplyPre(const sg::Call& c) {
    if (!IsClient() || !c.object || c.object == g_applying || RU::PreOff()) return sg::Verdict::Run;
    const int kind = KindOf(c.object);
    if (kind < 0) return sg::Verdict::Run;
    const int32_t off = R::FindParamOffset(c.function, L"pickedfilename");
    if (off < 0) return sg::Verdict::Run;
    std::wstring name = R::ToString(*reinterpret_cast<const R::FName*>(c.locals + off));
    if (name == L"None") name.clear();
    Key prefix = 0;
    bool clear = false;
    const Pick pick = TranslatePick(c.object, name, prefix, clear);
    if (pick != Pick::Host) {
        if (pick == Pick::Own && g_drillArmed) ++g_counts.ownRefused;
        SayNotShared(pick);
        return sg::Verdict::Cancel;   // never applied here, never asked of the host
    }
    EL::ElementId eid = EL::kInvalidId;
    if (!PF::SharedTarget(c.object, EL::ElementType::Prop, eid)) return sg::Verdict::Run;   // a copy the host does not own is the game's
    RQ::Pending p;
    p.eid = eid;
    p.row = RQ::kFamily;
    p.target.Set(c.object);
    p.verb[0] = static_cast<char>(clear ? kOpClear : kOpShow);
    if (!clear) PrefixToVerb(prefix, p.verb + 1);
    if (RQ::Ask(p, N::PropActFamily::PictureName)) {
        ++g_counts.asked;
        UE_LOGI("custom_picture: CLIENT picked '%ls' for %s eid %u -- asked of the host", name.c_str(), kKinds[kind].name,
                static_cast<unsigned>(eid));
    }
    return sg::Verdict::Cancel;
}

// HOST: the picker's pick ran on the host's own piece. Its paint's POST told the name (custom_picture_host's OnPaintPost); here the
// picture goes to the head of the encode queue.
void OnApplyPost(const sg::Call& c) {
    if (!IsHost() || !c.object || c.object == g_applying) return;
    const int kind = KindOf(c.object);
    if (kind < 0) return;
    std::wstring name;
    ReadName(c.object, name);
    UE_LOGI("custom_picture: HOST picked '%ls' for its %s", name.c_str(), kKinds[kind].name);
    host::OnPick(c.object);
    // The apply sets `filename` and the texture itself: a frame's re-pick runs no paint the host's paint POST would see (only a fresh
    // piece's BeginPlay paint follows its first pick), so the pick tells its own name. Changed drops a repeat by its signature.
    coop::prop_act_state::Changed(c.object);
}

// ---- the host's judge and run ----

// The name the request shows on `piece`: empty for the clear, else the host's own row of the prefix in the piece's list (the first row
// with it, as the client's FindByPrefix reads, so one id under two names writes the first). A client names only what the host shows
// (MTA's server keeps a whitelist of what a client may change, CGame.cpp:2740-2750). The term that refuses, none when it fits.
// Pure over the row set and the piece's list (`listed` false: the piece belongs to none), so the boot selftest drives it.
std::optional<Tally> ResolveRequest(const N::PropActRequestPayload& req, bool listed, names::List list,
                                    const std::vector<host::Announced>& rows, std::wstring& want) {
    want.clear();
    const uint8_t op = static_cast<uint8_t>(req.verb[0]);
    if (op != kOpShow && op != kOpClear) return Tally::FitFamilyArg;
    for (size_t i = op == kOpShow ? 1 + kPrefixBytes : 1; i < sizeof(req.verb); ++i)
        if (req.verb[i] != 0) return Tally::FitFamilyArg;
    if (op == kOpClear) return std::nullopt;
    if (!listed) return Tally::FitFamilyRule;
    const Key prefix = PrefixOfVerb(req.verb + 1);
    for (const host::Announced& a : rows) {
        if (a.row.list != list || PrefixOf(a.row.id) != prefix) continue;
        want = a.row.name;
        return std::nullopt;
    }
    return Tally::FitFamilyArg;
}

std::optional<Tally> NameOfRequest(const N::PropActRequestPayload& req, void* piece, std::wstring& want) {
    PP::Piece kind = PP::Piece::Poster;
    names::List list = names::List::Posters;
    const bool listed = PP::PieceOf(piece, kind) && PP::ListOf(piece, kind, list);
    return ResolveRequest(req, listed, list, host::Rows(), want);
}

std::optional<Tally> Judge(N::Session&, uint8_t, const N::PropActRequestPayload& req, void* piece) {
    std::wstring want;
    const std::optional<Tally> refused = NameOfRequest(req, piece, want);
    if (refused == Tally::FitFamilyArg) ++g_counts.refusedArg;
    else if (refused == Tally::FitFamilyRule) ++g_counts.refusedRule;
    return refused;
}

// The pick on the host's copy, as the asker's would have run it, inside the feedback scope the engine opens. The paint's POST tells
// every client (custom_picture_host's OnPaintPost). A piece that already shows it is the asker's stale copy: it is sent the state.
bool ApplyHostRun(N::Session&, uint8_t slot, const N::PropActRequestPayload& req, void* piece) {
    std::wstring want;
    const int kind = KindOf(piece);
    if (kind < 0 || NameOfRequest(req, piece, want)) return false;
    std::wstring have;
    if (ReadName(piece, have) && have == want) {
        coop::prop_act_state::SendStateTo(slot, piece);
        return true;
    }
    R::FName* const field = NameField(piece);
    const R::FName previous = field ? *field : R::FName{};
    const bool ran = Apply(piece, kind, want);
    if (!ran || !ReadName(piece, have) || have != want) {
        // The paint did not run, or left the name as it was: the engine refuses and sends the asker the host's own state. A paint
        // that never ran has written the field alone, so the previous name goes back and no copy is told a name nothing painted.
        if (!ran && field) *field = previous;
        ++g_counts.refusedUnread;
        return false;
    }
    ++g_counts.taken;
    UE_LOGI("custom_picture: HOST slot %u picked '%ls' for %s eid %u", static_cast<unsigned>(slot), want.c_str(), kKinds[kind].name,
            EidOf(piece));
    host::OnPick(piece);   // its picture is read and announced first
    return true;
}

// The fields of the pieces' record the name owns, on every peer: the piece's `filename` rides strings[1][0]. The family's state is the
// only writer of it (a record that births a copy leaves the class default); a record a client authors that the host applies (the
// awaited birth, the hand mirror) is judged here.
// The core is pure: `announced` answers whether the host shows `name` in the piece's list (the host's table, in play), and a
// record with no string at the claimed field is refused, since it names nothing to judge.
using AnnouncedFn = bool (*)(const std::wstring& name, void* ctx);
bool AcceptRecordName(const ue_wrap::save_record::SaveRecord& rec, bool listed, AnnouncedFn announced, void* ctx) {
    if (rec.strings.size() < 2 || rec.strings[1].empty()) return false;
    const std::wstring& name = rec.strings[1][0];
    if (name.empty() || name == L"None") return true;
    return listed && announced(name, ctx);
}

bool AcceptClientRecord(void* actor, uint8_t, const ue_wrap::save_record::SaveRecord& rec) {
    PP::Piece kind = PP::Piece::Poster;
    names::List list = names::List::Posters;
    const bool listed = PP::PieceOf(actor, kind) && PP::ListOf(actor, kind, list);
    return AcceptRecordName(rec, listed, [](const std::wstring& name, void* ctx) {
        return host::IsAnnounced(*static_cast<names::List*>(ctx), name);
    }, &list);
}

const PF::WatchDef kWatches[] = {
    {kRowFrame, kTagBase + 0, &OnApplyPre, "frame's pick", kDead, &OnApplyPost},
    {kRowHeld, kTagBase + 1, &OnApplyPre, "held poster's pick", kDead, &OnApplyPost},
    {kRowRug, kTagBase + 2, &OnApplyPre, "held rug's pick", kDead, &OnApplyPost},
    {kRowFlag, kTagBase + 3, &OnApplyPre, "flag's pick", kDead, &OnApplyPost},
};
static_assert(sizeof(kWatches) / sizeof(kWatches[0]) == kKindCount, "one watch per kind");

// The hints a refused ask speaks are the engine's (HostRefuse takes a reason only): a judge's refusal says "You can't do that with
// this item". The queue and the pace are the old lane's: a pick is a click, so an honest sender's rate is far under the bound.
const PF::Family kFamily = {
    .id = static_cast<uint8_t>(N::PropActFamily::PictureName),
    .name = "picture name",
    .target = EL::ElementType::Prop,
    .apply = PF::Apply::HostRun,
    .watches = kWatches,
    .watchCount = kKindCount,
    .judge = &Judge,
    .serveBudget = {4.0f, 4.0f},
    .queueDepth = 8,
    .applyHostRun = &ApplyHostRun,
    .wanted = true,              // a pick is a set-state: the newest wins
    .ignoresReservation = true,  // a pick holds nothing of the slot's and moves nothing of another's
    .ignoresHold = true,         // and the frame the host last held is a piece a client may pick for
    .stateKind = kStateKind,
    .stateClasses = kClasses,
    .read = &ReadState,
    .write = &WriteState,
    .valid = &ValidState,
};
const PF::Registrar kRegister(kFamily);

}  // namespace

void Install(N::Session* session) {
    g_session = session;
    if (g_installed) return;
    g_installed = true;
    for (size_t i = 0; i < kKindCount && !ClaimOff(); ++i)
        coop::prop_record_claims::DeclareFieldsOwnedElsewhere(kKinds[i].cls, {{ue_wrap::save_record::RecordGroup::Strings, 1, 0, 1}},
                                                              coop::prop_record_claims::KeepScope::EveryPeer, &AcceptClientRecord);
}

void HeldReferenced(IdSet& into) { coop::prop_act_state::ForEachHeld(kStateKind, &HeldName, &into); }

void OnDisconnect() {
    if (g_counts.asked || g_counts.taken || g_counts.refusedArg || g_counts.refusedRule || g_counts.refusedUnread || g_counts.shown)
        UE_LOGI("custom_picture: session end -- client asks %u, shown %u; host picks taken %u, refused %u (arg), %u (rule), %u (unread)",
                g_counts.asked, g_counts.shown, g_counts.taken, g_counts.refusedArg, g_counts.refusedRule, g_counts.refusedUnread);
    g_applying = nullptr;
    g_counts = Counts{};
}

Counts Read() {
    Counts c = g_counts;
    c.held = coop::prop_act_state::HeldOf(kStateKind);
    return c;
}

namespace {

N::PropActRequestPayload RequestOf(uint8_t op, Key prefix) {
    N::PropActRequestPayload req{};
    req.family = static_cast<uint8_t>(N::PropActFamily::PictureName);
    req.verb[0] = static_cast<char>(op);
    if (op == kOpShow) PrefixToVerb(prefix, req.verb + 1);
    return req;
}

host::Announced RowFor(names::List list, const wchar_t* name, uint8_t first) {
    host::Announced a;
    a.row.list = list;
    a.row.name = name;
    a.row.id[0] = first;
    a.row.id[7] = 0x5A;
    return a;
}

// The judge's resolution over a fixed row set.
void TestJudge(const std::function<void(bool, const char*)>& check) {
    const std::vector<host::Announced> rows = {
        RowFor(names::List::Posters, L"first.png", 0x11),
        RowFor(names::List::Posters, L"second.png", 0x11),   // the same id under another name: the first row's name wins
        RowFor(names::List::Rugs, L"rug.png", 0x22),
    };
    std::wstring want;
    check(!ResolveRequest(RequestOf(kOpClear, 0), true, names::List::Posters, rows, want) && want.empty(),
          "the clear verb fits and names nothing");
    check(ResolveRequest(RequestOf(kOpShow, PrefixOf(rows[0].row.id)), true, names::List::Posters, rows, want) == std::nullopt &&
              want == L"first.png",
          "a prefix of a row of the piece's list names that row");
    check(ResolveRequest(RequestOf(kOpShow, PrefixOf(rows[1].row.id)), true, names::List::Posters, rows, want) == std::nullopt &&
              want == L"first.png",
          "one id under two names writes the first row's name");
    Id unknown{};
    unknown[0] = 0x77;
    check(ResolveRequest(RequestOf(kOpShow, PrefixOf(unknown)), true, names::List::Posters, rows, want) == Tally::FitFamilyArg,
          "a prefix no row has is refused as an argument");
    check(ResolveRequest(RequestOf(kOpShow, PrefixOf(rows[2].row.id)), true, names::List::Posters, rows, want) == Tally::FitFamilyArg,
          "a prefix of another list's row is refused as an argument: only the piece's own list is scanned");
    check(ResolveRequest(RequestOf(kOpShow, PrefixOf(rows[0].row.id)), false, names::List::Posters, rows, want) == Tally::FitFamilyRule,
          "a piece of no picture list is refused by the rule");
    check(ResolveRequest(RequestOf(9, 0), true, names::List::Posters, rows, want) == Tally::FitFamilyArg,
          "an op that is neither show nor clear is refused as an argument");
    N::PropActRequestPayload stray = RequestOf(kOpClear, 0);
    stray.verb[5] = 1;
    check(ResolveRequest(stray, true, names::List::Posters, rows, want) == Tally::FitFamilyArg,
          "a clear with a byte past the op is refused as an argument");
    stray = RequestOf(kOpShow, PrefixOf(rows[0].row.id));
    stray.verb[1 + kPrefixBytes] = 1;
    check(ResolveRequest(stray, true, names::List::Posters, rows, want) == Tally::FitFamilyArg,
          "a show with a byte past the prefix is refused as an argument");
}

bool OnlyShown(const std::wstring& name, void*) { return name == L"shown.png"; }

ue_wrap::save_record::SaveRecord RecordNamed(const wchar_t* name) {
    ue_wrap::save_record::SaveRecord rec;
    rec.strings.resize(2);
    rec.strings[1].push_back(name);
    return rec;
}

// The awaited and hand records' judge, with the host's table stood in for by `OnlyShown`.
void TestAccept(const std::function<void(bool, const char*)>& check) {
    check(AcceptRecordName(RecordNamed(L""), true, &OnlyShown, nullptr), "a record with an empty name is accepted");
    check(AcceptRecordName(RecordNamed(L"None"), true, &OnlyShown, nullptr), "a record naming None is accepted");
    check(AcceptRecordName(RecordNamed(L"shown.png"), true, &OnlyShown, nullptr), "a record naming an announced picture is accepted");
    check(!AcceptRecordName(RecordNamed(L"hidden.png"), true, &OnlyShown, nullptr), "a record naming an unannounced picture is refused");
    check(!AcceptRecordName(RecordNamed(L"\x00e9t\x00e9.png"), true, &OnlyShown, nullptr), "a record naming a non-ASCII name is refused");
    check(!AcceptRecordName(RecordNamed(std::wstring(61, L'a').append(L".png").c_str()), true, &OnlyShown, nullptr),
          "a record naming a name over 60 units is refused");
    check(!AcceptRecordName(RecordNamed(L"shown.png"), false, &OnlyShown, nullptr), "a record of a piece of no list is refused");
    ue_wrap::save_record::SaveRecord bare;
    check(!AcceptRecordName(bare, true, &OnlyShown, nullptr), "a record with no string group is refused");
    bare.strings.resize(2);
    check(!AcceptRecordName(bare, true, &OnlyShown, nullptr), "a record whose name group is empty is refused");
}

// The held names a table's eviction must keep: a held map seeded at boot, read through ForEachHeld, then emptied again.
void TestHeld(const std::function<void(bool, const char*)>& check) {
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
    coop::prop_act_state::OnClientWorldReady();
    const uint8_t zero[] = {'0', '.', 'p', 'n', 'g'};
    const uint8_t other[] = {'1', '.', 'p', 'n', 'g'};
    coop::prop_act_state::SeedHeldForSelftest(9, kStateKind, zero, sizeof(zero));
    coop::prop_act_state::SeedHeldForSelftest(10, static_cast<uint8_t>(kStateKind + 1), other, sizeof(other));   // another family's kind: not read
    IdSet used;
    HeldReferenced(used);
    check(used.size() == 1, "a name held for a copy not bound yet references the row of that name, and only a state of this kind");
    names::Row past, past2;
    past.list = past2.list = names::List::Posters;
    past.name = L"past.png";
    past2.name = L"past2.png";
    past.id[2] = 0x59;
    past2.id[2] = 0x5A;
    past.bytes = past2.bytes = 10;
    Id gone{};
    check(names::Take(past, nullptr, &HeldReferenced, &gone) == names::Took::Evicted && gone[0] == 1 && gone[1] == 0,
          "a full table keeps the row a held name references: the next oldest goes");
    coop::prop_act_state::OnClientWorldReady();
    check(names::Take(past2, nullptr, &HeldReferenced, &gone) == names::Took::Evicted && gone[0] == 0 && gone[1] == 0,
          "with nothing held the oldest unreferenced row is the first");
    names::Clear();
}

}  // namespace

void SelfTestFamily(const std::function<void(bool, const char*)>& check) {
    TestJudge(check);
    TestAccept(check);
    TestHeld(check);
}

}  // namespace coop::object_content::custom_picture
