// coop/dev/picture_drill_host.cpp -- the host's steps of the picture drill: its picture files (picture_drill_fixtures.cpp), the pieces
// spawned in front of its player (or 25 m behind it, the forged arm's) and painted with them, its names, and the judgements of a
// client's ask at the lane's own counts. See coop/dev/picture_drill.h.

#include "picture_drill_detail.h"

#include "coop/dev/drill_marker.h"
#include "coop/dev/rig_asset_folder.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/custom_picture/custom_picture_dev.h"
#include "coop/custom_picture/custom_picture_names.h"
#include "coop/props/prop_act_host.h"
#include "coop/props/prop_act_state.h"
#include "coop/props/prop_save_data.h"
#include "coop/text/utf8_codec.h"

#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/class_resolve.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/engine/engine.h"

#include <algorithm>
#include <cstdio>
#include <string>
#include <vector>

namespace coop::dev::picture_drill::detail {

namespace DM  = coop::dev::drill_marker;
namespace CP  = coop::custom_picture;
namespace CPD = coop::custom_picture::dev;
namespace CPH = coop::prop_act_host;
namespace N   = coop::net;
namespace CR  = ue_wrap::class_resolve;
namespace E   = ue_wrap::engine;
namespace MGP = ue_wrap::main_gamemode_pictures;
namespace R   = ue_wrap::reflection;

namespace {

enum class HSt {
    Begin, FixtureWatch, FixtureImport, WaitReady, Spawned, Painted, JoinWait, WaitPick, WaitServe, WaitForge, WaitForgeServe,
    JoinAnnounce, RecordClientWait, BirthHold, BirthDrop, BirthFind, BirthBound,
    WaitRecord, DenyRow, DenyRepainted, DenyGone, DenyServed, RefreshWait, RefreshImport, RefreshAnnounce, HostileIn, HostileTrigger,
    KeptWait, Rejoin, RejoinImport, RejoinPick, Consent, Finished
};
HSt g_h = HSt::Begin;
uint64_t g_stepAt = 0;
CP::Counts g_base;
uint32_t g_refusedBase = 0;    // the engine's refusal replies to the drill's client before the arm's ask
uint32_t g_reachBase = 0;      // and the ones among them for reach
uint32_t g_toldBase = 0;       // the name states told to every client for the first piece before the arm's ask
constexpr uint8_t kNameKind = 18;   // the state kind of the picture name family
void* g_birthOld = nullptr;    // the birth arm: the flag Hold Object took, which the new flag's search skips
uint32_t g_birthOldEid = 0;    // and its element id
uint32_t g_republishBase = 0; // the record arm: the host's re-publishes of a kept record before the forged one
uint32_t g_importBase = 0;     // an import: the POSTs before the call
uint32_t g_owedBase = 0;       // the deny arm: the denials the host owed before the client's answer
std::wstring g_root;           // the rig's asset folder: the only place the fixtures are written
CPD::Id g_oldId{};             // the refresh arms: the id the host announced for the piece before its refresh
bool g_rejoined = false;       // the two-life arms: the client left after its first life, as the arm has it
bool g_released = false;       // several and later: the held encodes were let go
bool g_hung = false;           // the consent arms: the fourth piece is hung

// One piece the arm spawns: its kind, a frame's size (0..3, else -1; the size picks the frame's class), the list its kind reads and,
// for a poster, whether it is the WALL piece (poster_c_C) placed the way the game's own placement makes it.
struct Spec {
    Arm kind;
    int dim;
    MGP::List list;
    bool wall = false;
};

struct Piece {
    const PieceKind* kind = nullptr;
    MGP::List list = MGP::List::PicsH;
    bool wall = false;   // placed already named: its own begin play painted it
    ue_wrap::CachedObjRef ref;
    uint32_t eid = 0;
};
std::vector<Piece> g_pieces;

void Go(HSt s) {
    g_h = s;
    g_stepAt = Now();
}

// The replies the engine sent the drill's client (slot 1) that refused an ask: every reason but Granted. A pick or a forged ask is
// served when the family's run counts (`taken`) or one of these rises; a word's arrival says nothing of the serve.
uint32_t Refusals() { return CPH::AnsweredTotal(1) - CPH::AnsweredFor(1, N::PropActReason::Granted); }

// The counts the arm's own ask is judged against, taken when the asker is about to act.
void MarkServeBase() {
    g_base = CP::Read();
    g_refusedBase = Refusals();
    g_reachBase = CPH::AnsweredFor(1, N::PropActReason::Reach);
    g_toldBase = g_pieces.empty() ? 0u : coop::prop_act_state::dev::ToldOf(g_pieces[0].eid, kNameKind);
}

bool Late(const char* why, uint64_t boundMs) {
    if (Now() - g_stepAt <= boundMs) return false;
    Invalid("%s", why);
    return true;
}

std::vector<Spec> SpecsOf(Arm cur) {
    using L = MGP::List;
    switch (cur) {
    case Arm::Cross:
        return {{Arm::Frame, 0, L::PicsH}, {Arm::Frame, 1, L::PicsS}, {Arm::Frame, 2, L::PicsV}, {Arm::Frame, 3, L::PicsT},
                {Arm::Poster, -1, L::Posters}, {Arm::Rug, -1, L::Rugs}, {Arm::Flag, -1, L::Flags},
                // The wall poster only: the wall rug (rug_c_C) is not in the building family (building_state.cpp:28-33), so a client may
                // hold no copy of it at all; whether it should is a question for the lane, not for this arm.
                {Arm::Poster, -1, L::Posters, true}};
    case Arm::Join: return {{Arm::Frame, 0, L::PicsH}, {Arm::Poster, -1, L::Posters}, {Arm::Rug, -1, L::Rugs}};
    // forged: the far frame the request names and a second one painted with picture 1, so the picture the request asks for is a real
    // announced one of the frame's list
    case Arm::Forged: return {{Arm::Frame, 0, L::PicsH}, {Arm::Frame, 0, L::PicsH}};
    case Arm::Birth: return {{Arm::Flag, -1, L::Flags}};
    // hostile: one frame the host's own file paints; the ids forge adds the pieces the forged rows name, and a last one that paints
    // with the file, which is the announce the forge rides on
    case Arm::Hostile: return std::vector<Spec>(CurrentForge() == Forge::Ids ? CPD::kForgedIds + 1 : 1, Spec{Arm::Frame, 0, L::PicsH});
    // the two-life arms: three pictures of one list (cached paints its fourth when the client has left)
    case Arm::Rejoin:
    case Arm::Cached:
    case Arm::Damaged:
    case Arm::Several:
    case Arm::Later:
    case Arm::Click:
    case Arm::Remember:
    case Arm::Kept:
    case Arm::No: return std::vector<Spec>(fixture::kPerList, Spec{Arm::Frame, 0, L::PicsH});
    case Arm::Nothing: return {};
    case Arm::Frame: return {{cur, 0, L::PicsH}, {cur, 0, L::PicsH}};
    case Arm::Poster: return {{cur, -1, L::Posters}, {cur, -1, L::Posters}};
    case Arm::Rug: return {{cur, -1, L::Rugs}, {cur, -1, L::Rugs}};
    case Arm::Flag: return {{cur, -1, L::Flags}, {cur, -1, L::Flags}};
    default: return {{Arm::Frame, 0, L::PicsH}};   // ownpick, deny, policyoff, record, record_client: one frame
    }
}

// The lists the arm's pieces read, each once.
std::vector<MGP::List> ListsOfArm() {
    if (CurrentArm() == Arm::Nothing) return {MGP::List::PicsH};   // no piece before the fourth, which goes in this list
    std::vector<MGP::List> lists;
    for (const Spec& spec : SpecsOf(CurrentArm()))
        if (std::find(lists.begin(), lists.end(), spec.list) == lists.end()) lists.push_back(spec.list);
    return lists;
}

// The arms whose pieces the host paints with its own pictures.
bool PaintsFixtures(Arm cur) { return cur != Arm::Off && cur != Arm::Ownpick && cur != Arm::Record; }

// The picture a piece is painted with: a pick arm's two pieces take picture 0 and 1, a two-life or consent arm's take a picture
// each, every other arm's take picture 0.
int PictureOf(size_t piece) { return UsesTwoPictures() || IsTwoLifeArm() || IsConsentArm() ? static_cast<int>(piece) : 0; }

// The arms whose pieces stand painted before the client joins, so the host's readiness for them is its own player's.
bool PaintsBeforeJoin() { return CurrentArm() == Arm::Join || IsConsentArm(); }

// A custom piece: its `custom` flag set before its begin play, where it has one.
void PreBegin(void*, void* actor) {
    int32_t off = -1;
    uint8_t mask = 0;
    if (R::FindBoolProperty(R::ClassOf(actor), L"custom", off, mask) && off >= 0) *(static_cast<uint8_t*>(actor) + off) |= mask;
}

// A wall poster as the game's own placement makes it: the deferred spawn of the placed class with its picture's name (and the
// custom flag) written before it finishes, so its own begin play paints it. prop_poster_C::put() does exactly this
// (BeginDeferredActorSpawnFromClass of its posterClass, `filename` and `Custom` set, FinishSpawningActor); it reads the player's aim
// first, which a drill cannot hold still, so the spawn it makes is made here.
void* PlaceWall(const PieceKind& k, const ue_wrap::FVector& at, const std::wstring& picture) {
    const CR::Resolved rc = CR::ResolveClass(k.cls, CR::AnyFamily(), CR::Load::Immediate);
    if (!rc.cls) return nullptr;
    const ue_wrap::FVector scale{1.f, 1.f, 1.f};
    const ue_wrap::FRotator rot{0.f, 0.f, 0.f};
    void* const p = E::BeginDeferredSpawn(rc.cls, at, rot, 1, &scale);
    if (!p) return nullptr;
    const int32_t nameOff = R::FindPropertyOffset(R::ClassOf(p), L"filename");
    if (nameOff < 0) return nullptr;
    *reinterpret_cast<R::FName*>(static_cast<uint8_t*>(p) + nameOff) = ue_wrap::fname_utils::StringToFName(picture);
    int32_t off = -1;
    uint8_t mask = 0;
    if ((R::FindBoolProperty(R::ClassOf(p), L"Custom", off, mask) || R::FindBoolProperty(R::ClassOf(p), L"custom", off, mask)) && off >= 0)
        *(static_cast<uint8_t*>(p) + off) |= mask;
    return E::FinishDeferredSpawn(p, at, rot, &scale) ? p : nullptr;
}

constexpr size_t kPerRow = 10;   // more pieces than that stand in rows 80 cm apart

// Piece `n` of a row of `count`, `dist` cm along the host player's facing.
bool SpawnOne(const Spec& spec, size_t n, size_t count, float dist) {
    void* const me = coop::players::Registry::Get().Local();
    ue_wrap::FVector at{};
    if (!me || !E::TryGetActorLocation(me, at)) return false;
    const ue_wrap::FVector fwd = E::GetActorForwardVector(me);
    const float first = -60.f * static_cast<float>(std::min(count, kPerRow) - 1);
    const float side = first + 120.f * static_cast<float>(n % kPerRow);
    const float ahead = dist + 80.f * static_cast<float>(n / kPerRow);
    const ue_wrap::FVector to{at.X + fwd.X * ahead - fwd.Y * side, at.Y + fwd.Y * ahead + fwd.X * side, at.Z};
    const PieceKind& kind = spec.wall ? WallKind() : spec.kind == Arm::Frame ? FrameKind(spec.dim) : KindOf(spec.kind);
    void* const p = spec.wall ? PlaceWall(kind, to, fixture::Name(PictureOf(g_pieces.size()))) : SpawnPiece(kind, to);
    if (!p) return false;
    Piece pc;
    pc.kind = &kind;
    pc.list = spec.list;
    pc.wall = spec.wall;
    pc.ref.Set(p);
    g_pieces.push_back(std::move(pc));
    Fact("spawned %ls at (%.0f, %.0f, %.0f), list %u", kind.cls, to.X, to.Y, to.Z, static_cast<unsigned>(spec.list));
    return true;
}

// The pieces of the arm, side by side.
bool SpawnPieces(float dist) {
    const std::vector<Spec> specs = SpecsOf(CurrentArm());
    for (size_t n = 0; n < specs.size(); ++n)
        if (!SpawnOne(specs[n], n, specs.size(), dist)) return false;
    return true;
}

// The fourth picture, written and imported; the piece that shows it is spawned once the import posted.
bool AddFourth() {
    if (!fixture::Add(g_root, MGP::List::PicsH, fixture::kPerList)) {
        Invalid("the fourth picture could not be written");
        return false;
    }
    g_importBase = fixture::Posts();
    if (!fixture::Import()) {
        Invalid("the game's importAssets did not run");
        return false;
    }
    return true;
}

// Every piece has its element id: a prop's, or for the wall poster the one the building lane's row of it holds (its key is the row's
// name). The first piece without one is named in `unnamed`.
bool PiecesNamed(const wchar_t*& unnamed) {
    for (Piece& p : g_pieces) {
        void* const a = p.ref.Get();
        if (a && !p.eid) p.eid = EidOf(a);
        if (a && p.eid) continue;
        unnamed = p.kind->cls;
        return false;
    }
    return true;
}

// The first `count` pieces' words (their element ids and the hash of the names they hold), in order.
void SendWords(coop::net::Session& s, size_t count) {
    for (size_t i = 0; i < count && i < g_pieces.size(); ++i) {
        const Piece& p = g_pieces[i];
        std::wstring name;
        ReadName(p.ref.Get(), name);
        DM::Send(s, DM::Tag::kPicture, PieceWord(p.eid, name));
        Fact("%ls eid %u holds '%ls' -- told the client", p.kind->cls, p.eid, name.c_str());
    }
}

// Each piece's word and, after it, the id of the picture the host announced for what it shows (the first bits of it).
void SendBatch(coop::net::Session& s) {
    for (const Piece& p : g_pieces) {
        std::wstring name;
        ReadName(p.ref.Get(), name);
        DM::Send(s, DM::Tag::kPicture, PieceWord(p.eid, name));
        CPD::Id id{};
        const bool known = CPD::AnnouncedId(static_cast<uint8_t>(p.list), name, id);
        DM::Send(s, DM::Tag::kPicture, kIdWord | (known ? IdBitsOf(id) : 0u));
        Fact("%ls eid %u list %u holds '%ls' (announced: %s) -- told the client", p.kind->cls, p.eid, static_cast<unsigned>(p.list),
             name.c_str(), known ? "yes" : "no");
    }
    DM::Send(s, DM::Tag::kPicture, kAllSent);
}

bool AllAnnounced() {
    for (size_t i = 0; i < g_pieces.size(); ++i)
        if (!CPD::Announced(static_cast<uint8_t>(g_pieces[i].list), fixture::Name(PictureOf(i)))) return false;
    return true;
}

// Every piece holds the name of its picture: the host's own pick (or its placement) has painted it.
bool AllPainted() {
    for (size_t i = 0; i < g_pieces.size(); ++i) {
        std::wstring name;
        if (!ReadName(g_pieces[i].ref.Get(), name) || name != fixture::Name(PictureOf(i))) return false;
    }
    return true;
}

}  // namespace

void* SpawnPiece(const PieceKind& k, const ue_wrap::FVector& at) {
    const CR::Resolved rc = CR::ResolveClass(k.cls, CR::AnyFamily(), CR::Load::Immediate);
    return rc.cls ? E::SpawnActor(rc.cls, at, false, &PreBegin, nullptr) : nullptr;
}

void HostTick(coop::net::Session& s) {
    switch (g_h) {
    case HSt::Begin: {
        // RuleOn reads the rule once the host's world has settled; its gamemode is asked to import after.
        if (!RuleOn()) return;
        if (CurrentArm() == Arm::Hostile && CurrentForge() == Forge::Off)
            return Invalid("the hostile arm needs picture_forge (begin, wrongid, ihdr, bomb, filter, rows or ids) on both peers");
        // several and later: one picture is encoded and announced, the other two wait for the client's first row. A pick goes to
        // the front of the encode queue, so the one released first is the last picked.
        if (CurrentArm() == Arm::Several || CurrentArm() == Arm::Later) CPD::HoldReadbacks(1);
        if (!PaintsFixtures(CurrentArm())) return Go(HSt::WaitReady);
        std::string dir, why;
        if (!coop::dev::rig_asset_folder::Check(&dir, &why)) return Invalid("fixtures need rig_asset_folder: %s", why.c_str());
        g_root = coop::text::FromUtf8Lossy(dir.data(), dir.size());
        fixture::ArmWatch();
        return Go(HSt::FixtureWatch);
    }
    case HSt::FixtureWatch: {
        if (!fixture::WatchReady()) {
            Late("the watch on importAssets never settled", kBoundMs);
            return;
        }
        if (!fixture::Write(g_root, ListsOfArm())) return Invalid("the picture files could not be written");
        g_importBase = fixture::Posts();
        if (!fixture::Import()) return Invalid("the game's importAssets did not run");
        return Go(HSt::FixtureImport);
    }
    case HSt::FixtureImport:
        // The call is synchronous: the POST is in the count by this tick.
        if (fixture::Posts() == g_importBase) {
            Late("importAssets never posted", kBoundMs);
            return;
        }
        for (const Spec& spec : SpecsOf(CurrentArm()))
            for (int n = 0; n < fixture::kPerList; ++n)
                if (!fixture::Listed(spec.list, n)) return Invalid("the game's list %u does not hold picture %d after the import", static_cast<unsigned>(spec.list), n);
        Fact("the game imported the drill's pictures");
        return Go(HSt::WaitReady);
    case HSt::WaitReady:
        // The join and consent arms' pieces stand and are painted before the client joins; the others wait for its join to end.
        if (PaintsBeforeJoin() ? coop::players::Registry::Get().Local() == nullptr : !PeerSaid(kReady)) return;
        if (!SpawnPieces(CurrentArm() == Arm::Forged ? -kForgedAwayCm : kSpawnAheadCm)) return Invalid("the pieces did not spawn");
        Go(HSt::Spawned);
        return;
    case HSt::Spawned: {
        const wchar_t* unnamed = L"";
        if (!PiecesNamed(unnamed)) {
            if (Now() - g_stepAt > kBoundMs) Invalid("a spawned %ls took no element id", unnamed);
            return;
        }
        if (PaintsFixtures(CurrentArm())) {
            if (CurrentArm() == Arm::Hostile && CurrentForge() == Forge::Ids) {
                // The pieces the forged rows name are painted first (their names are no file of the host's); the last piece, which
                // paints with picture 0, is left until the client's copies of those have been through its gate.
                for (size_t i = 0; i < CPD::kForgedIds; ++i)
                    if (!CallPick(g_pieces[i].ref.Get(), CPD::ForgedName(i))) return Invalid("the host's own pick did not run");
                // The marker ring keeps 32 tokens per tag (drill_marker.cpp:15): 40 words and kAllSent would push the first nine out
                // before the client reads them. One word names the range (the first piece's id, the count); the copies' names are
                // CPD::ForgedName(k) on both sides, so the range must be consecutive.
                for (size_t i = 1; i < CPD::kForgedIds; ++i)
                    if (g_pieces[i].eid != g_pieces[0].eid + i)
                        return Invalid("the forged-name pieces' element ids are not consecutive (piece %zu holds %u after %u)", i,
                                       g_pieces[i].eid, g_pieces[i - 1].eid);
                DM::Send(s, DM::Tag::kPicture, kData | (static_cast<uint32_t>(CPD::kForgedIds) << 16) | (g_pieces[0].eid & 0xFFFFu));
                Fact("the %zu forged-name pieces are eids %u.. -- told the client the range", CPD::kForgedIds, g_pieces[0].eid);
                DM::Send(s, DM::Tag::kPicture, kAllSent);
                return Go(HSt::HostileIn);
            }
            for (size_t i = 0; i < g_pieces.size(); ++i) {   // a wall piece was placed with its name
                if (g_pieces[i].wall) continue;
                const uint32_t told = coop::prop_act_state::dev::ToldOf(g_pieces[i].eid, kNameKind);
                if (!CallPick(g_pieces[i].ref.Get(), fixture::Name(PictureOf(i)))) return Invalid("the host's own pick did not run");
                // The pick's POST tells the clients inside the call; past the join a pick that told none is the defect itself
                // (prop_act_state_off is its red), and the client's FAIL, anchored on its family write, could never arm.
                if (!PaintsBeforeJoin() && coop::prop_act_state::dev::ToldOf(g_pieces[i].eid, kNameKind) == told)
                    return Fail("the host ran the pick and told no client");
            }
            return Go(HSt::Painted);
        }
        if (CurrentArm() == Arm::Ownpick) {
            SendWords(s, 1);
            return Go(HSt::Finished);
        }
        for (const Piece& p : g_pieces)   // record: the host names its frame
            if (!CallPick(p.ref.Get(), p.kind->host)) return Invalid("the host's own pick did not run");
        SendWords(s, g_pieces.size());
        MarkServeBase();
        g_republishBase = coop::prop_save_data::dev::RepublishedOwn();
        return Go(HSt::WaitRecord);
    }
    case HSt::Painted:
        // Every picture is encoded and announced: the client's table can hold it before it is told what to judge. The join arm's pieces
        // are painted before any client exists, and the host encodes only for a peer, so its readiness is the paint: the encodes and
        // the announces follow the joiner's world-ready, and the names reach its copies before their rows (the family's snapshot).
        if (PaintsBeforeJoin() ? !AllPainted() : !AllAnnounced()) {
            Late(PaintsBeforeJoin() ? "a piece the host painted does not hold its picture's name" : "a picture the host painted was never announced",
                 kBoundMs);
            return;
        }
        if (IsConsentArm()) return Go(HSt::Consent);   // the client judges; the host releases its hold and hangs on its words
        switch (CurrentArm()) {
        case Arm::Cross: SendBatch(s); return Go(HSt::Finished);
        case Arm::Join:
            // The pieces stand painted: the rig launches the joiner on this line.
            Fact("join: every piece is painted -- the joiner may come");
            return Go(HSt::JoinWait);
        case Arm::Forged: SendWords(s, 1); MarkServeBase(); return Go(HSt::WaitForge);
        case Arm::RecordClient: SendWords(s, 1); return Go(HSt::RecordClientWait);
        case Arm::Birth: return Go(HSt::BirthHold);
        case Arm::Hostrefresh:
        case Arm::Clientrefresh: SendBatch(s); return Go(HSt::RefreshWait);   // the first look: the piece and the id it shows
        case Arm::Hostile: return Go(HSt::Finished);   // the announce is the forge's trigger: the client's watcher says the verdict
        case Arm::Deny: SendWords(s, 1); return Go(HSt::DenyRow);
        case Arm::Policyoff: SendWords(s, 1); return Go(HSt::Finished);
        case Arm::Rejoin:
        case Arm::Cached:
        case Arm::Damaged: SendBatch(s); return Go(HSt::KeptWait);   // the client leaves once its store keeps the pictures
        default:
            SendWords(s, 1);
            MarkServeBase();
            return Go(HSt::WaitPick);
        }
    case HSt::JoinWait:
        if (!PeerSaid(kReady)) return;  // the joiner's world is ready: its copies' names come now, its table's rows as the encodes land
        return Go(HSt::JoinAnnounce);
    case HSt::JoinAnnounce: {
        // The host encoded nothing before this peer: the announce of each picture is the word's id, so the words wait for it. A
        // two-life arm's pieces take their element ids again: the host was alone in between.
        const wchar_t* unnamed = L"";
        if (!PiecesNamed(unnamed) || !AllAnnounced()) {
            Late("a picture the host painted was never announced after the joiner came", kBoundMs);
            return;
        }
        SendBatch(s);
        return Go(HSt::Finished);
    }
    case HSt::WaitPick:
        if (!PeerSaid(kPicked)) {
            Late("the client's pick word never came", kWalkBoundMs);
            return;
        }
        return Go(HSt::WaitServe);
    case HSt::WaitServe: {
        // The serve is the family's own run (`taken`) or the engine's refusal reply to the asker; a word's arrival says nothing of it.
        const CP::Counts c = CP::Read();
        if (Refusals() > g_refusedBase) return Fail("the host refused the client's pick (%u refusal(s))", Refusals() - g_refusedBase);
        if (c.taken == g_base.taken) {
            Late("the client's ask was never served", kBoundMs);
            return;
        }
        std::wstring name;
        ReadName(g_pieces[0].ref.Get(), name);
        if (name != fixture::Name(1)) return Fail("the host's piece holds '%ls', not the picked picture", name.c_str());
        // The paint's POST has run inside the family's run: it told the clients its name, or (prop_act_state_off) it told none, and the
        // client's own FAIL, anchored on its family write, can then never arm.
        if (coop::prop_act_state::dev::ToldOf(g_pieces[0].eid, kNameKind) == g_toldBase)
            return Fail("the host ran the pick and told no client");
        SendWords(s, 1);
        return Go(HSt::Finished);
    }
    case HSt::DenyRow:
        // The client holds picture 0's row and has parked its Want (the policy is still ask): the host shows picture 1 instead.
        if (!PeerSaid(kRowSeen)) {
            Late("the client never parked picture 0's row", kBoundMs);
            return;
        }
        if (!CallPick(g_pieces[0].ref.Get(), fixture::Name(1))) return Invalid("the host's repaint with picture 1 did not run");
        return Go(HSt::DenyRepainted);
    case HSt::DenyRepainted:
        if (!CPD::Announced(static_cast<uint8_t>(g_pieces[0].list), fixture::Name(1))) {
            Late("picture 1 was never announced", kBoundMs);
            return;
        }
        // Picture 0's key retired when the piece let it go; its row stays, cold, until the host's own refresh drops it.
        g_importBase = fixture::Posts();
        if (!fixture::Import()) return Invalid("the host's refresh (importAssets) did not run");
        return Go(HSt::DenyGone);
    case HSt::DenyGone:
        if (fixture::Posts() == g_importBase) {
            Late("the host's refresh never posted", kBoundMs);
            return;
        }
        if (CPD::Announced(static_cast<uint8_t>(g_pieces[0].list), fixture::Name(0))) {
            Late("the host still keeps picture 0 after its refresh", kBoundMs);
            return;
        }
        g_owedBase = CPD::DenialsOwed();
        DM::Send(s, DM::Tag::kPicture, kRetired);
        Fact("picture 0 is no longer kept: the client may answer");
        return Go(HSt::DenyServed);
    case HSt::DenyServed:
        // The client's Want for picture 0 reached the host and was decided (denied, or its denial withheld by the red).
        if (CPD::DenialsOwed() == g_owedBase) {
            Late("the client never asked for picture 0 after its answer", kBoundMs);
            return;
        }
        Fact("the host decided %u denial(s) of picture 0's Want", CPD::DenialsOwed() - g_owedBase);
        DM::Send(s, DM::Tag::kPicture, kServed);
        return Go(HSt::Finished);
    case HSt::RefreshWait: {
        // The client's first look is done. hostrefresh: the host rewrites picture 0's file under the same name and has the game import
        // (its importAssets POST re-reads every announced picture in use). clientrefresh: the host repaints the piece with picture 1,
        // so the client holds picture 0 with no piece showing it and imports then.
        if (!PeerSaid(kShown)) {
            Late("the client never sent kShown (its first look)", kBoundMs);
            return;
        }
        const uint8_t list = static_cast<uint8_t>(g_pieces[0].list);
        if (!CPD::AnnouncedId(list, fixture::Name(0), g_oldId)) return Invalid("the host has no announced id for picture 0");
        if (CurrentArm() == Arm::Clientrefresh) {
            if (!CallPick(g_pieces[0].ref.Get(), fixture::Name(1))) return Invalid("the host's repaint with picture 1 did not run");
            return Go(HSt::RefreshAnnounce);
        }
        if (!fixture::Rewrite(g_root, ListsOfArm(), 0)) return Invalid("picture 0's file could not be written again");
        g_importBase = fixture::Posts();
        if (!fixture::Import()) return Invalid("the game's importAssets did not run");
        return Go(HSt::RefreshImport);
    }
    case HSt::RefreshImport:
        if (fixture::Posts() == g_importBase) {
            Late("the host's importAssets never posted", kBoundMs);
            return;
        }
        return Go(HSt::RefreshAnnounce);
    case HSt::RefreshAnnounce: {
        // The picture the piece shows now is announced (hostrefresh: picture 0 under a new id; clientrefresh: picture 1): the client's
        // second look is told the piece and the id.
        const bool same = CurrentArm() == Arm::Hostrefresh;
        CPD::Id id{};
        if (!CPD::AnnouncedId(static_cast<uint8_t>(g_pieces[0].list), fixture::Name(same ? 0 : 1), id) || (same && id == g_oldId)) {
            Late("the host never announced the refreshed picture", kBoundMs);
            return;
        }
        std::wstring name;
        ReadName(g_pieces[0].ref.Get(), name);
        DM::Send(s, DM::Tag::kPicture, PieceWord(g_pieces[0].eid, name));
        DM::Send(s, DM::Tag::kPicture, kIdWord | IdBitsOf(id));
        DM::Send(s, DM::Tag::kPicture, kRefreshed);
        Fact("the piece holds '%ls' and the host announced its refreshed id -- told the client", name.c_str());
        return Go(HSt::Finished);
    }
    case HSt::HostileIn:
        if (!PeerSaid(kPiecesIn)) {
            Late("the client's copies of the forged-name pieces never all passed its gate", kBoundMs);
            return;
        }
        if (!CallPick(g_pieces[CPD::kForgedIds].ref.Get(), fixture::Name(0))) return Invalid("the host's own pick did not run");
        return Go(HSt::HostileTrigger);
    case HSt::HostileTrigger:
        // The announce of picture 0 is the forge's trigger: it queues the forged rows with it.
        if (!CPD::Announced(static_cast<uint8_t>(g_pieces[CPD::kForgedIds].list), fixture::Name(0))) {
            Late("picture 0 was never announced", kBoundMs);
            return;
        }
        return Go(HSt::Finished);
    case HSt::WaitForge:
        if (!PeerSaid(kForged)) {
            Late("the client's forged word never came", kBoundMs);
            return;
        }
        return Go(HSt::WaitForgeServe);
    case HSt::WaitForgeServe: {
        const CP::Counts c = CP::Read();
        std::wstring name;
        ReadName(g_pieces[0].ref.Get(), name);
        if (c.taken > g_base.taken) return Fail("a forged out-of-reach pick landed: the host's frame holds '%ls'", name.c_str());
        if (Refusals() == g_refusedBase) {
            Late("the forged ask was never refused", kBoundMs);
            return;
        }
        if (CPH::AnsweredFor(1, N::PropActReason::Reach) == g_reachBase)
            return Fail("the forged out-of-reach ask was refused, but not for its reach: the host's frame holds '%ls'", name.c_str());
        if (name != fixture::Name(0)) return Fail("the host's frame holds '%ls' after the refusal", name.c_str());
        Fact("the forged ask was refused for its reach and answered; the frame keeps '%ls'", name.c_str());
        SendWords(s, 1);
        return Go(HSt::Finished);
    }
    case HSt::RecordClientWait: {
        // The client's copy took the host's name through the family's write (its word): the host sends that copy a record with a
        // blank name, the one thing the client's keep must hold against. The host's own name is put back at once; no paint runs.
        if (!PeerSaid(kShown)) {
            Late("the client's copy never took the host's name", kBoundMs);
            return;
        }
        void* const piece = g_pieces[0].ref.Get();
        const std::wstring key = piece ? ue_wrap::prop::GetKeyString(piece) : std::wstring();
        const int32_t off = piece ? R::FindPropertyOffset(R::ClassOf(piece), L"filename") : -1;
        if (key.empty() || key == L"None" || off < 0) return Invalid("the host's frame has no record key or no filename to blank");
        R::FName* const field = reinterpret_cast<R::FName*>(static_cast<uint8_t*>(piece) + off);
        const R::FName held = *field;
        *field = ue_wrap::fname_utils::StringToFName(L"None");
        const bool sent = coop::prop_save_data::PublishToSlot(&s, 1, piece, key);
        *field = held;
        if (!sent) return Invalid("the host's record with a blank name could not be sent");
        DM::Send(s, DM::Tag::kPicture, kRecordSent);
        Fact("sent the client's copy a record of '%ls' with a blank name", key.c_str());
        return Go(HSt::Finished);
    }
    case HSt::BirthHold: {
        // The host's player picks the named flag up with the game's own `Hold Object`, as its hand key does.
        void* const me = coop::players::Registry::Get().Local();
        void* const flag = g_pieces[0].ref.Get();
        bool collected = false;
        if (!me || !flag || !E::CallMainPlayerHoldObject(me, flag, collected)) return Invalid("the game's Hold Object did not run on the flag");
        Fact("the host's player holds the named flag (Hold Object, collected=%d)", collected ? 1 : 0);
        if (!collected) return Invalid("the game's Hold Object did not take the flag into the hand (collected=0)");
        g_birthOld = flag;   // the new flag is any other: the pre-hold one is never the piece this arm judges
        g_birthOldEid = g_pieces[0].eid;
        return Go(HSt::BirthDrop);
    }
    case HSt::BirthDrop: {
        // And lets it go with the game's own drop (simulateDrop): the hold's record births a new flag with its name, no picker.
        void* const me = coop::players::Registry::Get().Local();
        void* const fn = me ? R::FindDispatchFunctionCached(R::ClassOf(me), L"simulateDrop") : nullptr;
        ue_wrap::ParamFrame f(fn);
        if (!fn || !f.valid() || !f.Set<bool>(L"dontCollect", true) || !ue_wrap::Call(me, f)) return Invalid("the game's drop (simulateDrop) did not run");
        Fact("the host's player dropped the flag (simulateDrop, not into the inventory)");
        return Go(HSt::BirthFind);
    }
    case HSt::BirthFind: {
        // The new flag: the one live flag of this world that holds picture 0's name and is not the piece Hold Object took.
        struct Find { void* found = nullptr; std::wstring name; } find;
        find.name = fixture::Name(0);
        void* const base = ue_wrap::object_index::ClassByName(L"prop_flag_C");
        ue_wrap::object_index::ForEachInstanceOfKind(base, [](void* ctx, void* obj, int32_t) {
            Find& f = *static_cast<Find*>(ctx);
            std::wstring name;
            if (f.found || obj == g_birthOld) return;
            const uint32_t eid = EidOf(obj);
            if (ReadName(obj, name) && name == f.name && eid != 0 && eid != g_birthOldEid) f.found = obj;
        }, &find);
        if (!find.found) {
            Late("the drop never gave a named flag with an element id", kBoundMs);
            return;
        }
        g_pieces[0].ref.Set(find.found);
        g_pieces[0].eid = EidOf(find.found);
        Fact("the dropped flag is the new piece eid %u, born holding '%ls'", g_pieces[0].eid, find.name.c_str());
        SendWords(s, 1);   // its word first: the client binds its copy, says so, and only then is the picture's id said
        return Go(HSt::BirthBound);
    }
    case HSt::BirthBound: {
        // The client's copy of the new piece is bound, so the host's tells of it (its birth drain, its paint's POST) are on the stream
        // before this word: the id and the end word come now.
        if (!PeerSaid(kBound)) {
            Late("the client's copy of the new piece was never bound", kBoundMs);
            return;
        }
        CPD::Id id{};
        if (!CPD::AnnouncedId(static_cast<uint8_t>(g_pieces[0].list), fixture::Name(0), id)) {
            Late("picture 0 is not announced", kBoundMs);
            return;
        }
        DM::Send(s, DM::Tag::kPicture, kIdWord | IdBitsOf(id));
        DM::Send(s, DM::Tag::kPicture, kAllSent);
        return Go(HSt::Finished);
    }
    case HSt::WaitRecord: {
        // The forged record went before the client's word on the one ordered stream: it has landed on the host, and the field keep
        // has re-published the host's own record if it took it. This arm judges the HOST: a client's record writes only its own copy
        // (a client keeps its own value of the field, an every-peer claim), so the verdict is that the host's piece names its own
        // name after the record's receive, and nothing is told to the client.
        if (!PeerSaid(kForged)) {
            Late("the client's forged record word never came", kBoundMs);
            return;
        }
        std::wstring name;
        ReadName(g_pieces[0].ref.Get(), name);
        const uint32_t kept = coop::prop_save_data::dev::RepublishedOwn() - g_republishBase;
        Fact("the forged record landed: the host's frame holds '%ls', %u kept record(s) re-published", name.c_str(), kept);
        if (name != KindOf(Arm::Frame).host) return Fail("a client's forged record wrote the frame's picture: it holds '%ls'", name.c_str());
        if (kept < 1) return Invalid("no forged record reached the field keep (see the host's record lane lines)");
        char said[160];
        std::snprintf(said, sizeof(said), "a client's forged record did not write the host's frame: it still holds '%ls'", name.c_str());
        return Pass(said);
    }
    case HSt::KeptWait:
        return;   // the client's leave moves on (HostOnDisconnect)
    case HSt::Rejoin:
        // The host is alone. cached paints a fourth piece with a picture the client's store has never held.
        if (CurrentArm() != Arm::Cached) return Go(HSt::JoinWait);
        if (!AddFourth()) return;
        return Go(HSt::RejoinImport);
    case HSt::RejoinImport: {
        if (fixture::Posts() == g_importBase) {
            Late("the host's importAssets never posted", kBoundMs);
            return;
        }
        if (!fixture::Listed(MGP::List::PicsH, fixture::kPerList)) return Invalid("the game's list does not hold the fourth picture");
        const size_t n = g_pieces.size();
        if (!SpawnOne(Spec{Arm::Frame, 0, MGP::List::PicsH}, n, std::max<size_t>(n, 1), kSpawnAheadCm))
            return Invalid("the fourth piece did not spawn");
        return Go(HSt::RejoinPick);
    }
    case HSt::RejoinPick:
        if (!CallPick(g_pieces.back().ref.Get(), fixture::Name(fixture::kPerList))) return Invalid("the host's own pick did not run");
        return Go(IsConsentArm() ? HSt::Consent : HSt::JoinWait);
    case HSt::Consent:
        // The client's words: its first row is in (several, later), and it wants the fourth picture hung.
        if (!g_released && PeerSaid(kRowSeen)) {
            CPD::HoldReadbacks(SIZE_MAX);
            g_released = true;
            Fact("the client's first row is in: the held encodes go");
        }
        if (!g_hung && PeerSaid(kHang)) {
            g_hung = true;
            if (!AddFourth()) return;
            return Go(HSt::RejoinImport);
        }
        return;
    case HSt::Finished:
        return;
    }
}

void HostEnd() {
    for (Piece& p : g_pieces)
        if (void* const a = p.ref.Get()) E::DestroyActor(a);
    g_pieces.clear();
    fixture::End();
}

// A peer's disconnect. After the client's kReady the arm ends INVALID (the client left mid-arm) and the drill end runs through
// the verdict: the pieces destroyed, the files deleted, importAssets once more. Before it, the disconnect is a boot relaunch (the
// client died before its world was ready): the host keeps its state, its pieces and its fixtures, and waits for the relaunched
// client's kReady. A verdict already said (here, or by the client: its kEnded) leaves no second one, and the end runs.
// In a two-life arm, kept or remember, the first leave after the client's kKept is the arm's own: the host keeps pieces and files,
// takes its marker base anew, so the first life's words are gone, and waits for the next.
void HostOnDisconnect() {
    if (Ended() || PeerSaid(kEnded)) return HostEnd();
    if (!PeerSaid(kReady)) return;
    if ((IsTwoLifeArm() || CurrentArm() == Arm::Kept || CurrentArm() == Arm::Remember) && !g_rejoined && PeerSaid(kKept)) {
        g_rejoined = true;
        MarkBase();
        for (Piece& p : g_pieces) p.eid = 0;
        Fact("the client left with its pictures kept -- waiting for it to come back");
        return Go(IsConsentArm() ? HSt::Consent : HSt::Rejoin);
    }
    Invalid("the client left mid-arm");
}

}  // namespace coop::dev::picture_drill::detail
