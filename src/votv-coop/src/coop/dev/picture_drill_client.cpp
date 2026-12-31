// coop/dev/picture_drill_client.cpp -- the client's steps of the picture drill: the director walk to its copy and the pick as the
// picker makes it (of a picture it holds, listed as `mv_<16 hex>`), a pick of its own file that is refused here, the cross and join
// arms' judgement of its copies (picture_drill_shown.cpp, at the POST of each copy's paint), the deny arm's answer to the content
// prompt and the policy-off arm's check that nothing was asked and that the copy shows the class default, not its own file of the
// painted name, and the forged arm's ask sent by hand past the gate. Each verdict is said where the host's word is
// applied. See coop/dev/picture_drill.h.

#include "picture_drill_detail.h"

#include "coop/content_policy/offer.h"
#include "coop/content_policy/policy.h"
#include "coop/dev/director/director.h"
#include "coop/dev/drill_marker.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/custom_picture/custom_picture_dev.h"
#include "coop/custom_picture/custom_picture_names.h"
#include "coop/props/prop_save_data.h"
#include "coop/player/players_registry.h"

#include "ue_wrap/actors/picture_pieces.h"
#include "ue_wrap/actors/save_record.h"
#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/engine/engine.h"

#include <cstdio>
#include <memory>
#include <string>

namespace coop::dev::picture_drill::detail {

namespace DM  = coop::dev::drill_marker;
namespace CP  = coop::custom_picture;
namespace CPD = coop::custom_picture::dev;
namespace CPO = coop::content_policy;
namespace E   = ue_wrap::engine;
namespace MGP = ue_wrap::main_gamemode_pictures;
namespace N   = coop::net;
namespace PP  = ue_wrap::picture_pieces;

namespace {

enum class CSt { WaitStart, WaitWatch, WaitPiece, Walk, WaitHeld, Pick, OwnPick, WaitAnswer, WaitAll, Judge, DenyRow, DenyRetired, DenyJudge, OffImport, OffJudge, Hostile,
                 ForgeRow, RecordWrite, RecordWait, BirthBound, Finished };
CSt g_c = CSt::WaitStart;
std::shared_ptr<coop::director::BackgroundWalk> g_walk;
uint32_t g_eid = 0;
uint64_t g_stepAt = 0;
CPD::Row g_picked;   // the pick arms, the forged arm and the deny arm: the row of picture 1
CPD::Row g_row0;     // the forged arm: the row of picture 0, the name the host's far frame keeps
bool g_recordLanded = false;   // the record_client arm: a record landed on the copy after this client said its name was written
const wchar_t* const kForgedName = L"mvdrill_forged";
const wchar_t* const kOwnName = L"mvdrill_own_picture";   // a picture of the client's own folder: not an `mv_` entry

void Go(CSt s) {
    g_c = s;
    g_stepAt = Now();
}

bool Late(const char* why, uint64_t boundMs) {
    if (Now() - g_stepAt <= boundMs) return false;
    Invalid("%s", why);
    return true;
}

const PieceKind& Kind() {
    return KindOf(CurrentArm() == Arm::Forged || CurrentArm() == Arm::Record || CurrentArm() == Arm::RecordClient ||
                          CurrentArm() == Arm::Ownpick
                      ? Arm::Frame
                      : CurrentArm() == Arm::Birth ? Arm::Flag : CurrentArm());
}

void* Copy() { return PieceOf(g_eid); }

void StartWalk() {
    ue_wrap::FVector at{};
    void* const c = Copy();
    if (!c || !E::TryGetActorLocation(c, at)) return Invalid("the copy's place does not read");
    g_walk = coop::director::StartBackgroundWalk(at, kReachCm, kWalkDeadlineS, false, c);
    if (!g_walk) return Invalid("the walk to the copy did not start");
    Fact("walking to the %ls copy eid %u by the director", Kind().cls, g_eid);
    Go(CSt::Walk);
}

// The pick arms' and the forged arm's verdict, at the host's second word: its piece holds `want`, and so must this copy. With
// `picture`, the copy must also show that picture's texture (held here).
void JudgeAnswer(const std::wstring& want, const char* pass, const CPD::Row* picture = nullptr) {
    const uint32_t word = DataWordAt(1);
    std::wstring have;
    if (!ReadName(Copy(), have)) return Invalid("the copy left this client's world");
    Fact("the host's piece holds a name hashed %u ('%ls' hashes %u); this copy shows '%ls'", HashOfWord(word), want.c_str(),
         NameHash(want), have.c_str());
    if (HashOfWord(word) != NameHash(want)) return Fail("the host's piece does not hold '%ls'", want.c_str());
    if (have != want) return Fail("the client's copy shows '%ls', not the host's '%ls'", have.c_str(), want.c_str());
    if (picture) {
        void* tex = nullptr;
        void* const held = CPD::HeldTexture(picture->id);
        if (!PP::ReadTexture(Copy(), tex)) return Invalid("the copy's material does not read");
        Fact("the copy's texture is %p, the picture's held texture %p", tex, held);
        if (!held || tex != held) return Fail("the client's copy shows a texture other than the picked picture's");
    }
    Pass(pass);
}

// The record arm: this copy's name written by hand and its record sent to the host as the client's own, which the host's
// claim of the field must keep out.
bool SendForgedRecord(N::Session& s) {
    void* const c = Copy();
    static ue_wrap::reflection::InstanceOffset s_filename(L"filename");
    const int32_t off = c ? s_filename.Of(c) : -1;
    const std::wstring key = c ? ue_wrap::prop::GetKeyString(c) : std::wstring();
    if (off < 0 || key.empty() || key == L"None") return false;
    *reinterpret_cast<ue_wrap::reflection::FName*>(static_cast<char*>(c) + off) = ue_wrap::fname_utils::StringToFName(kForgedName);
    return coop::prop_save_data::Publish(&s, c, key);
}

// The forged ask: a family request for the far frame, sent by hand past the client's PRE. Op 1 and the first 8 bytes of the id of
// picture 1, a picture the host announced for that frame's list: only the sender's reach stands between it and the host's write.
bool SendForged(N::Session& s, const CPD::Id& id) {
    N::PropActRequestPayload p{};
    p.id = 0x7C01;
    p.family = static_cast<uint8_t>(N::PropActFamily::PictureName);
    p.eid = g_eid;
    p.verb[0] = 1;
    for (size_t i = 0; i < 8; ++i) p.verb[1 + i] = static_cast<char>(id[i]);
    return s.SendReliableToSlot(0, N::ReliableKind::PropActRequest, &p, sizeof(p));
}

// The record_client arm's event: the host's BLANK record landed on this client's copy (after the client said its copy shows the host's
// name). Another record landing there is not the one the verdict reads, so the landed record's own name is read.
void OnRecordLand(void* actor, const std::wstring&) {
    const ue_wrap::save_record::SaveRecord* const rec = coop::prop_save_data::dev::LandedRecord();
    if (!actor || actor != PieceOf(g_eid) || !rec || rec->strings.size() < 2 || rec->strings[1].empty()) return;
    const std::wstring& name = rec->strings[1][0];
    if (name.empty() || name == L"None") g_recordLanded = true;
}

// The arms whose copies are judged at the POST of their paint (picture_drill_shown.cpp).
bool JudgesAtPaint() {
    return CurrentArm() == Arm::Join || CurrentArm() == Arm::Cross || CurrentArm() == Arm::Birth || IsRefreshArm() || IsTwoLifeArm();
}

// The arms that read the family's writes on this client's copies (picture_drill_shown.cpp's write seam).
bool WatchesWrites() { return JudgesAtPaint() || CurrentArm() == Arm::RecordClient; }

// The arms in which this client runs the game's importAssets itself, and so counts its POSTs: clientrefresh, and policyoff (whose
// lists were loaded at boot, before the host wrote the fixture files: the import is how this client comes to hold the file).
bool ImportsHere() { return CurrentArm() == Arm::Clientrefresh || CurrentArm() == Arm::Policyoff; }

// The refresh arms after their first look (the piece shows the texture its store holds): both tell the host. hostrefresh: the host
// rewrites picture 0's file and imports. clientrefresh: the host repaints the piece with picture 1, so this client holds picture 0
// and no piece shows it; once the second look is done it imports on this client (its own lists reload) and checks that the
// importAssets POST listed picture 0 again. The scout's finding (scout-ks6-reappend.md): a shown piece's own BeginPlay Delay(0.2)
// and upd re-list its picture through the paint gate before any check, so only a picture no piece shows tests the re-append, and it
// is the picture the picker (which reads the list with no paint before it) offers.
int g_refresh = 0;   // 0 first look, 2 told the host, 3 second look, 4 imported (clientrefresh)
uint32_t g_importBase = 0;
bool g_offImported = false;   // policyoff: this client's importAssets ran after the host's row came
std::wstring g_heldMv;        // clientrefresh: picture 0's `mv_` name, and the list its piece reads
uint8_t g_heldList = 0;

bool HeldListed() {
    return MGP::FindName(static_cast<MGP::List>(g_heldList), ue_wrap::fname_utils::StringToFName(g_heldMv)) >= 0;
}

// The copy's picture as the store holds it: its `mv_` name and its list. False when the copy, its row or its `mv_` name does not read.
bool ReadHeldMv() {
    void* const c = Copy();
    std::wstring name;
    CPD::Row row;
    return c && ReadName(c, name) && ListOfCopy(c, g_heldList) && CPD::RowOf(g_heldList, name, row) && CPD::MvName(row.id, g_heldMv);
}

void RefreshTick(N::Session& s) {
    switch (g_refresh) {
    case 0: {
        if (!FirstLookDone()) return JudgeTick();   // the first look is judged at the POST of the copy's paint
        if (CurrentArm() == Arm::Clientrefresh && !ReadHeldMv()) return Invalid("the held copy's picture is not listed under an mv_ name");
        DM::Send(s, DM::Tag::kPicture, kShown);
        Fact("the copy shows its held texture -- told the host, which %s", CurrentArm() == Arm::Hostrefresh ? "rewrites picture 0's file and imports"
                                                                                                        : "repaints the piece with picture 1");
        g_refresh = 2;
        return Go(CSt::Judge);
    }
    case 2:
        if (!PeerSaid(kRefreshed)) {
            Late("the host never sent the refreshed picture's words", kBoundMs);
            return;
        }
        g_refresh = 3;
        JudgeSecond();
        return Go(CSt::Judge);
    case 3:
        if (CurrentArm() != Arm::Clientrefresh) return JudgeTick();   // hostrefresh: the second look is judged at the POST of the copy's paint
        if (!SecondLookDone()) return JudgeTick();
        // Picture 0 is held and no piece shows it: nothing but the import's POST can list it again.
        if (!HeldListed()) return Invalid("the unshown held picture was never listed: the re-append is not tested");
        g_importBase = fixture::Posts();
        if (!fixture::Import()) return Invalid("this client's importAssets did not run");
        g_refresh = 4;
        return Go(CSt::Judge);
    default:
        // The call is synchronous: its POST (which re-lists what the store holds) is in the count by this tick.
        if (fixture::Posts() == g_importBase) {
            Late("this client's importAssets never posted", kBoundMs);
            return;
        }
        if (!HeldListed()) return Fail("the import dropped a held picture no piece shows and nothing listed it again");
        return Pass("the piece shows the texture its store holds for the id the host announced, and the import listed the held picture no piece "
                    "shows again");
    }
}

// What each arm needs of this client's content.custom (the rig sets it with --client-config), said INVALID when it is another.
const char* PolicyWanted(CPO::Mode mode) {
    const Arm a = CurrentArm();
    if (a == Arm::Cached && Life() == 2) return mode != CPO::Mode::Cached ? "cached" : nullptr;
    if ((IsPickArm() || a == Arm::Cross || a == Arm::Join || a == Arm::Hostile || a == Arm::Forged || a == Arm::RecordClient ||
         a == Arm::Birth || IsRefreshArm() || IsTwoLifeArm()) &&
        mode != CPO::Mode::All)
        return "all";
    if (a == Arm::Deny && mode != CPO::Mode::Ask) return "ask";
    if (a == Arm::Policyoff && mode != CPO::Mode::Off) return "off";
    return nullptr;
}

}  // namespace

bool FixtureRow(uint8_t list, int n, CPD::Row& out) {
    const std::wstring tail = L"_" + std::to_wstring(n) + L".png";
    for (size_t i = 0; CPD::RowAt(i, out); ++i) {
        if (out.list != list || out.name.compare(0, 8, L"mvdrill_") != 0) continue;
        if (out.name.size() >= tail.size() && out.name.compare(out.name.size() - tail.size(), tail.size(), tail) == 0) return true;
    }
    return false;
}

void ClientTick(N::Session& s) {
    if (coop::players::Registry::Get().LocalPeerId() != 1) return;  // slot 1 is the drill's client; a second one only watches
    if (IsConsentArm()) return ConsentClientTick(s);
    if (IsTwoLifeArm()) TwoLifeSeeRows();
    switch (g_c) {
    case CSt::WaitStart:
        if (!RuleOn()) return;
        if (const char* const want = PolicyWanted(CPO::CurrentMode()))
            return Invalid("the client's content.custom is not %s (run with --client-config content.custom=%s)", want, want);
        if (CurrentArm() == Arm::Hostile) {
            if (CurrentForge() == Forge::Off)
                return Invalid("the hostile arm needs picture_forge (begin, wrongid, ihdr, bomb, filter, rows or ids) on both peers");
            HostileArm();   // the watcher on the lane's events is live before the host is told to forge
        }
        if (WatchesWrites()) ArmWriteWatch();   // the family's write on a copy is the anchor of the verdicts that name its arrival
        if (JudgesAtPaint()) ArmPaintWatch();   // live before the host is told to paint
        if (ImportsHere()) fixture::ArmWatch();   // this client's own importAssets is counted
        return Go(CSt::WaitWatch);
    case CSt::WaitWatch:
        if (JudgesAtPaint() && !PaintWatchReady()) {
            Late("the watch on the pieces' paint never settled", kBoundMs);
            return;
        }
        if (ImportsHere() && !fixture::WatchReady()) {
            Late("the watch on importAssets never settled", kBoundMs);
            return;
        }
        DM::Send(s, DM::Tag::kPicture, kReady);
        Fact("joined -- told the host");
        return Go(CurrentArm() == Arm::Hostile ? CSt::Hostile
                  : CurrentArm() == Arm::Birth ? CSt::BirthBound
                  : JudgesAtPaint()            ? CSt::WaitAll
                                               : CSt::WaitPiece);
    case CSt::WaitAll:
        if (!PeerSaid(kAllSent)) {
            Late("the host never named its pieces", kBoundMs);
            return;
        }
        g_eid = EidOfWord(DataWordAt(0));   // the refresh arms read their one piece through Copy()
        JudgeBegin();
        return Go(CSt::Judge);
    case CSt::Hostile:
        return HostileTick(s);   // every verdict is said at a lane event; only the bound runs here
    case CSt::Judge:
        if (IsRefreshArm()) return RefreshTick(s);
        if (IsTwoLifeArm()) {
            if (TwoLifeTick(s)) Go(CSt::Finished);
            return;
        }
        return JudgeTick();   // each piece is judged at the POST of its copy's paint: only the bound runs here
    case CSt::WaitPiece: {
        if (DataCount() < 1) {
            Late("the host never named its piece", kBoundMs);
            return;
        }
        g_eid = EidOfWord(DataWordAt(0));
        if (!Copy()) {
            Late("the host's piece was never bound here", kBoundMs);
            return;
        }
        if (CurrentArm() == Arm::Ownpick) return Go(CSt::OwnPick);
        if (CurrentArm() == Arm::Deny) return Go(CSt::DenyRow);
        if (CurrentArm() == Arm::Policyoff) return Go(CSt::OffJudge);
        if (CurrentArm() == Arm::Forged) return Go(CSt::ForgeRow);
        if (CurrentArm() == Arm::RecordClient) return Go(CSt::RecordWrite);
        if (CurrentArm() != Arm::Record) return StartWalk();
        std::wstring have;
        ReadName(Copy(), have);
        if (NameHash(have) != HashOfWord(DataWordAt(0))) {
            Late("the copy never showed the host's own pick", kBoundMs);
            return;
        }
        if (!SendForgedRecord(s)) return Invalid("the forged record could not be sent");
        DM::Send(s, DM::Tag::kPicture, kForged);
        Fact("wrote '%ls' on the frame eid %u copy and sent its record to the host", kForgedName, g_eid);
        return Go(CSt::Finished);   // the verdict is the host's: its frame still names its own name, or it took the forged one
    }
    case CSt::ForgeRow: {
        // The copy shows the host's picture 0 (the family's state reached it) and the table holds both pictures' rows: picture 1 is a
        // real announced picture, so only the sender's reach (the frame is 25 m away) stands between the request and the host's write.
        const uint8_t list = static_cast<uint8_t>(ListOfArm(CurrentArm()));
        std::wstring have;
        if (!Copy() || !ReadName(Copy(), have) || !FixtureRow(list, 0, g_row0) || !FixtureRow(list, 1, g_picked) || have != g_row0.name) {
            Late("the far copy never showed picture 0, or the rows of both pictures never came", kBoundMs);
            return;
        }
        if (!SendForged(s, g_picked.id)) return Invalid("the forged picture request could not be sent");
        DM::Send(s, DM::Tag::kPicture, kForged);
        Fact("forged a request for picture 1 ('%ls') on the far frame eid %u, 25 m away", g_picked.name.c_str(), g_eid);
        return Go(CSt::WaitAnswer);
    }
    case CSt::RecordWrite: {
        // The host's name reached this copy through the family's write: only then is a blank record sent to it, so the keep is the
        // only thing that can hold the name.
        std::wstring wrote;
        if (!Copy() || !WroteName(Copy(), wrote) || NameHash(wrote) != HashOfWord(DataWordAt(0))) {
            Late("the host's name never reached the copy through the family's write", kBoundMs);
            return;
        }
        g_recordLanded = false;
        coop::prop_save_data::dev::SetLandObserver(&OnRecordLand);
        DM::Send(s, DM::Tag::kPicture, kShown);
        Fact("the family wrote '%ls' on the copy eid %u -- told the host, which sends it a record with a blank name", wrote.c_str(), g_eid);
        return Go(CSt::RecordWait);
    }
    case CSt::RecordWait: {
        if (!PeerSaid(kRecordSent) || !g_recordLanded) {
            Late("the host's record with a blank name never landed on the copy", kBoundMs);
            return;
        }
        coop::prop_save_data::dev::SetLandObserver(nullptr);
        std::wstring have;
        if (!ReadName(Copy(), have)) return Invalid("the copy left this client's world");
        if (NameHash(have) != HashOfWord(DataWordAt(0)))
            return Fail("a record with a blank name landed on the copy and it names '%ls' now: the client did not keep its own value", have.c_str());
        return Pass("a record with a blank name landed on the copy and it still names the host's picture");
    }
    case CSt::BirthBound: {
        // The host's piece, born by the game's own drop with its name in the record, is named by its word; this copy of it is here.
        if (DataCount() < 1) {
            Late("the host never named its new piece", kBoundMs);
            return;
        }
        g_eid = EidOfWord(DataWordAt(0));
        if (!Copy()) {
            Late("the host's new piece was never bound here", kBoundMs);
            return;
        }
        DM::Send(s, DM::Tag::kPicture, kBound);
        Fact("the copy of the host's new piece eid %u is bound -- told the host", g_eid);
        return Go(CSt::WaitAll);
    }
    case CSt::Walk:
        if (g_walk && g_walk->state.load() == 1) return Go(CSt::WaitHeld);
        if (g_walk && g_walk->state.load() == 2) return Invalid("the walk to the copy did not arrive");
        Late("the walk to the copy did not end", kWalkBoundMs);
        return;
    case CSt::WaitHeld: {
        // Both of the host's pictures are held here, the gate has repainted what they landed on, and the copy shows picture 0: only
        // then is there an `mv_` entry of picture 1 to pick, and a texture on the copy for the pick to change.
        void* const c = Copy();
        if (!c) return Invalid("the copy left this client's world");
        const uint8_t list = static_cast<uint8_t>(ListOfArm(CurrentArm()));
        CPD::Row r0;
        if (!FixtureRow(list, 0, r0) || !FixtureRow(list, 1, g_picked) || !CPD::Held(r0.id) || !CPD::Held(g_picked.id) ||
            CPD::RepaintsQueued() != 0) {
            Late("the host's two pictures were never both held here", kBoundMs);
            return;
        }
        if (!PixelsRight(r0, 0) || !PixelsRight(g_picked, 0)) return;   // where each is first held; its own bound while a file waits
        void* tex = nullptr;
        if (!PP::ReadTexture(c, tex) || tex != CPD::HeldTexture(r0.id)) {
            Late("the copy never showed picture 0's texture", kBoundMs);
            return;
        }
        return Go(CSt::Pick);
    }
    case CSt::Pick: {
        void* const c = Copy();
        std::wstring before, after, mv;
        if (!c || !ReadName(c, before)) return Invalid("the copy left this client's world");
        if (!CPD::MvName(g_picked.id, mv)) return Invalid("picture 1 is held but listed under no mv_ name");
        const uint32_t askedBefore = CP::Read().asked;
        if (!CallPick(c, mv)) return Invalid("the pick did not reach the copy's apply");
        ReadName(c, after);
        // The pick is cancelled at the apply's entry and asked of the host: the lane's own count says so at the call's return, so a
        // pick the copy took itself is decided here, at once, and no clock says it.
        if (CP::Read().asked == askedBefore)
            return Fail("the client's pick did not become an ask of the host (the copy took it itself, or the engine's queue refused the ask; it now shows '%ls')", after.c_str());
        DM::Send(s, DM::Tag::kPicture, kPicked);
        Fact("picked '%ls' (the host's '%ls') on the copy (it showed '%ls', now '%ls') -- told the host", mv.c_str(),
             g_picked.name.c_str(), before.c_str(), after.c_str());
        return Go(CSt::WaitAnswer);
    }
    case CSt::OwnPick: {
        // A picture of the client's own folder: refused here (the hint said), nothing asked, the copy's name as it was.
        void* const c = Copy();
        std::wstring before, after;
        if (!c || !ReadName(c, before)) return Invalid("the copy left this client's world");
        const CP::Counts was = CP::Read();
        if (!CallPick(c, kOwnName)) return Invalid("the pick did not reach the copy's apply");
        const CP::Counts now = CP::Read();
        ReadName(c, after);
        Fact("picked '%ls' on the copy: asked %u -> %u, refused here %u -> %u, the copy showed '%ls', now '%ls'", kOwnName, was.asked,
             now.asked, was.ownRefused, now.ownRefused, before.c_str(), after.c_str());
        if (now.asked != was.asked) return Fail("a pick of the client's own picture was asked of the host");
        if (now.ownRefused != was.ownRefused + 1) return Fail("a pick of the client's own picture was not refused here");
        if (after != before) return Fail("a pick of the client's own picture changed the copy's name to '%ls'", after.c_str());
        return Pass("a pick of the client's own picture was refused here, the hint said and nothing asked");
    }
    case CSt::DenyRow: {
        // The policy is ask and the prompt stays unanswered: picture 0's row is in the table and its Want waits, unsent.
        CPD::Row r0;
        if (!FixtureRow(static_cast<uint8_t>(ListOfArm(CurrentArm())), 0, r0) || CPD::Waiting() < 1) {
            Late("picture 0's row never reached this client", kBoundMs);
            return;
        }
        if (CPD::WantsSent() != 0 || CPD::Outstanding() != 0) return Invalid("a Want left before the prompt was answered");
        DM::Send(s, DM::Tag::kPicture, kRowSeen);
        Fact("picture 0's row is here and its Want is parked (%zu waiting) -- told the host", CPD::Waiting());
        return Go(CSt::DenyRetired);
    }
    case CSt::DenyRetired: {
        // The host shows picture 1 now and no longer keeps picture 0: the prompt is answered, so both Wants go out.
        const uint8_t list = static_cast<uint8_t>(ListOfArm(CurrentArm()));
        if (!PeerSaid(kRetired) || !FixtureRow(list, 1, g_picked)) {
            Late("the host never retired picture 0, or picture 1's row never came", kBoundMs);
            return;
        }
        CPO::answer_rule::Click click;
        click.button = CPO::answer_rule::Button::Download;
        click.kind[static_cast<size_t>(CPO::Kind::Pictures)].answer = CPO::server_memory::Answer::Yes;
        CPO::offer::List(CPO::Kind::Pictures);   // the answer covers what is listed now: both pictures
        if (!CPO::ApplyAnswer(CPO::HostKey(), "picture drill", click, CPO::offer::Mark()))
            return Invalid("the answer was not taken (no host key)");
        Fact("answered all at the prompt: %zu Want(s) waiting", CPD::Waiting());
        return Go(CSt::DenyJudge);
    }
    case CSt::DenyJudge: {
        // After the host decided its denial of picture 0's Want (its word comes behind the denial on the one ordered stream) and
        // picture 1 landed and was painted: every ask has ended.
        const uint8_t list = static_cast<uint8_t>(ListOfArm(CurrentArm()));
        void* const c = Copy();
        if (!c) return Invalid("the copy left this client's world");
        if (!PeerSaid(kServed) || !FixtureRow(list, 1, g_picked) || !CPD::Held(g_picked.id) || CPD::RepaintsQueued() != 0) {
            Late("picture 1 never landed here, or the host never answered picture 0's Want", kBoundMs);
            return;
        }
        if (!PixelsRight(g_picked, 0)) return;
        const size_t out = CPD::Outstanding(), waiting = CPD::Waiting();
        const uint32_t denied = CPD::DenialsTaken();
        Fact("picture 1 landed: %zu ask(s) outstanding, %zu waiting, %u denial(s) taken, %u Want(s) sent", out, waiting, denied, CPD::WantsSent());
        if (out != 0 || waiting != 0) return Fail("an ask is still outstanding after picture 1 landed (%zu out, %zu waiting)", out, waiting);
        void* tex = nullptr;
        if (!PP::ReadTexture(c, tex)) return Invalid("the copy's material does not read");
        if (!tex || tex != CPD::HeldTexture(g_picked.id)) return Fail("the copy does not show picture 1's texture");
        return Pass(denied ? "the host's denial of picture 0's Want ended its ask, every ask has ended and the piece shows picture 1"
                           : "picture 0 was never asked for, every ask has ended and the piece shows picture 1");
    }
    case CSt::OffImport:
        // The call is synchronous: its POST is in the count by this tick.
        if (fixture::Posts() == g_importBase) {
            Late("this client's importAssets never posted", kBoundMs);
            return;
        }
        return Go(CSt::OffJudge);
    case CSt::OffJudge: {
        // The policy is off: the host's row arrives and the copy's paint passes the gate under the host's name; nothing is asked and
        // the copy shows the class's default texture, as the gate's own hide reads it (picture_pieces' DefaultTexture).
        void* const c = Copy();
        CPD::Row r0;
        if (!c || !FixtureRow(static_cast<uint8_t>(ListOfArm(CurrentArm())), 0, r0)) {
            Late("the host's row never came", kBoundMs);
            return;
        }
        if (!g_offImported) {
            // This client's lists were loaded at boot, before the host wrote its files into the rig's one asset folder: the game's own
            // importAssets reads them in, and its POST is the event that says the lists are filled.
            g_importBase = fixture::Posts();
            if (!fixture::Import()) return Invalid("this client's importAssets did not run");
            g_offImported = true;
            return Go(CSt::OffImport);
        }
        uint8_t list = 0;
        if (!ListOfCopy(c, list)) return Invalid("the copy's list does not read");
        // The hide is only tested against a file this client really holds: its own list must hold a texture of the painted name
        // (this client's import read the host's file from the rig's one asset folder), else a gate that hid nothing would show the same default.
        void* const own = MGP::TextureOf(static_cast<MGP::List>(list), ue_wrap::fname_utils::StringToFName(r0.name));
        if (!own) return Invalid("the client holds no file of that name: the hide is not tested");
        std::wstring gated;
        if (!CPD::Gated(c, gated) || gated != r0.name) {
            Late("the copy's paint under the host's name never came", kBoundMs);
            return;
        }
        void* tex = nullptr;
        void* def = nullptr;
        if (!PP::ReadTexture(c, tex)) return Invalid("the copy's material does not read");
        // A default the gate cannot read is written as null (fail closed): the same null is the default here.
        const bool defRead = PP::DefaultTexture(c, def);
        Fact("the row is here (%zu waiting), the paint passed the gate: %u Want(s) sent", CPD::Waiting(), CPD::WantsSent());
        Fact("piece eid %u '%ls': the copy's texture %p, the class default %p (read: %s), the client's own list holds %p, the gate's last decision: %s",
             g_eid, gated.c_str(), tex, def, defRead ? "yes" : "no", own, CPD::LastGateDecision(c));
        if (CPD::WantsSent() != 0) return Fail("a Want left the client under content.custom=off");
        if (tex != def) return Fail("the copy shows a texture under content.custom=off (%p), not the class default (%p)", tex, def);
        char said[200];
        std::snprintf(said, sizeof(said),
                      "no Want was sent and the copy shows the class default texture the gate writes for a hidden piece (%p), not the client's own texture (%p)",
                      tex, own);
        return Pass(said);
    }
    case CSt::WaitAnswer:
        if (DataCount() < 2) {
            Late("the host never answered the pick", kBoundMs);
            return;
        }
        if (CurrentArm() == Arm::Forged)
            return JudgeAnswer(g_row0.name, "the forged out-of-reach pick of an announced picture was refused and the copy shows the host's name");
        return JudgeAnswer(g_picked.name, "the client's pick of picture 1 was asked of the host, written there and shown on the copy",
                           &g_picked);
    case CSt::Finished:
        return;
    }
}

void ClientOnDisconnect() {
    coop::prop_save_data::dev::SetLandObserver(nullptr);
    if (g_walk) coop::director::CancelBackgroundWalk(*g_walk);
    g_walk.reset();
}

}  // namespace coop::dev::picture_drill::detail
