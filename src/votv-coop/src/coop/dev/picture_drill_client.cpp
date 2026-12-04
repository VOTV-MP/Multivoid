// coop/dev/picture_drill_client.cpp -- the client's steps of the picture drill: the director walk to its copy and the pick as the
// picker makes it, a joiner's judgement of its bound copies, and the forged arm's ask sent by hand past the gate. Each verdict is
// said where the host's word is applied. See coop/dev/picture_drill.h.

#include "picture_drill_detail.h"

#include "coop/dev/director/director.h"
#include "coop/dev/drill_marker.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/props/prop_save_data.h"
#include "coop/player/players_registry.h"
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"

#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/engine/engine.h"

#include <memory>
#include <string>

namespace coop::dev::picture_drill::detail {

namespace DM = coop::dev::drill_marker;
namespace E  = ue_wrap::engine;
namespace N  = coop::net;

namespace {

enum class CSt { WaitStart, WaitPiece, Walk, Pick, WaitAnswer, WaitAll, Finished };
CSt g_c = CSt::WaitStart;
std::shared_ptr<coop::director::BackgroundWalk> g_walk;
uint32_t g_eid = 0;
uint64_t g_stepAt = 0;
const wchar_t* const kForgedName = L"mvdrill_forged";

void Go(CSt s) {
    g_c = s;
    g_stepAt = Now();
}

bool Late(const char* why, uint64_t boundMs) {
    if (Now() - g_stepAt <= boundMs) return false;
    Invalid("%s", why);
    return true;
}

bool MayStart() {
    return coop::net_pump::HasAnnouncedWorldReady() && coop::join_progress::CurrentPhase() == coop::join_progress::Phase::Idle;
}

const PieceKind& Kind() {
    return KindOf(CurrentArm() == Arm::Forged || CurrentArm() == Arm::Record ? Arm::Frame : CurrentArm());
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

// The pick arms' and the forged arm's verdict, at the host's second word: its piece holds `want`, and so must this copy.
void JudgeAnswer(const std::wstring& want, const char* pass) {
    const uint32_t word = DataWordAt(1);
    std::wstring have;
    if (!ReadName(Copy(), have)) return Invalid("the copy left this client's world");
    Fact("the host's piece holds a name hashed %u ('%ls' hashes %u); this copy shows '%ls'", HashOfWord(word), want.c_str(),
         NameHash(want), have.c_str());
    if (HashOfWord(word) != NameHash(want)) return Fail("the host's piece does not hold '%ls'", want.c_str());
    if (have != want) return Fail("the client's copy shows '%ls', not the host's '%ls'", have.c_str(), want.c_str());
    Pass(pass);
}

// The join arm's verdict, once every piece the host named is bound here: each copy shows the host's name.
void JudgeJoin() {
    const uint32_t n = DataCount();
    for (uint32_t i = 0; i < n; ++i)
        if (!PieceOf(EidOfWord(DataWordAt(i)))) {
            Late("a named piece's copy was never bound here", kBoundMs);
            return;
        }
    for (uint32_t i = 0; i < n; ++i) {
        const uint32_t word = DataWordAt(i);
        std::wstring have;
        ReadName(PieceOf(EidOfWord(word)), have);
        Fact("eid %u: the host's name hashes %u; this copy shows '%ls' (%u)", EidOfWord(word), HashOfWord(word), have.c_str(),
             NameHash(have));
        if (HashOfWord(word) == 0) return Invalid("the host's piece eid %u holds no name", EidOfWord(word));
        if (NameHash(have) != HashOfWord(word))
            return Fail("the joiner's copy of eid %u shows '%ls', not the host's name", EidOfWord(word), have.c_str());
    }
    Pass("every frame, poster, rug and flag the host named shows its name on the joiner");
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

bool SendForged(N::Session& s) {
    N::CustomPicturePayload p{};
    p.eid = g_eid;
    const std::wstring name = kForgedName;
    p.len = static_cast<uint8_t>(name.size());
    for (size_t i = 0; i < name.size(); ++i) p.name[i] = static_cast<uint16_t>(name[i]);
    return s.SendReliable(N::ReliableKind::PictureAsk, &p, sizeof(p));
}

}  // namespace

void ClientTick(N::Session& s) {
    if (coop::players::Registry::Get().LocalPeerId() != 1) return;  // slot 1 is the drill's client; a second one only watches
    switch (g_c) {
    case CSt::WaitStart:
        if (!MayStart()) return;
        DM::Send(s, DM::Tag::kPicture, kReady);
        Fact("joined -- told the host");
        return Go(CurrentArm() == Arm::Join ? CSt::WaitAll : CSt::WaitPiece);
    case CSt::WaitAll:
        if (!PeerSaid(kAllSent)) {
            Late("the host never named its pieces", kBoundMs);
            return;
        }
        return JudgeJoin();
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
        if (CurrentArm() != Arm::Forged && CurrentArm() != Arm::Record) return StartWalk();
        std::wstring have;
        ReadName(Copy(), have);
        if (NameHash(have) != HashOfWord(DataWordAt(0))) {
            Late("the copy never showed the host's own pick", kBoundMs);
            return;
        }
        if (CurrentArm() == Arm::Record) {
            if (!SendForgedRecord(s)) return Invalid("the forged record could not be sent");
            DM::Send(s, DM::Tag::kPicture, kForged);
            Fact("wrote '%ls' on the frame eid %u copy and sent its record to the host", kForgedName, g_eid);
            return Go(CSt::WaitAnswer);
        }
        if (!SendForged(s)) return Invalid("the forged PictureAsk could not be sent");
        DM::Send(s, DM::Tag::kPicture, kForged);
        Fact("forged a PictureAsk of '%ls' for the frame eid %u 25 m away", kForgedName, g_eid);
        return Go(CSt::WaitAnswer);
    }
    case CSt::Walk:
        if (g_walk && g_walk->state.load() == 1) return Go(CSt::Pick);
        if (g_walk && g_walk->state.load() == 2) return Invalid("the walk to the copy did not arrive");
        Late("the walk to the copy did not end", kWalkBoundMs);
        return;
    case CSt::Pick: {
        void* const c = Copy();
        std::wstring before, after;
        if (!c || !ReadName(c, before)) return Invalid("the copy left this client's world");
        if (!CallPick(c, Kind().pick)) return Invalid("the pick did not reach the copy's apply");
        ReadName(c, after);
        DM::Send(s, DM::Tag::kPicture, kPicked);
        Fact("picked '%ls' on the copy (it showed '%ls', now '%ls') -- told the host", Kind().pick, before.c_str(), after.c_str());
        return Go(CSt::WaitAnswer);
    }
    case CSt::WaitAnswer:
        if (DataCount() < 2) {
            Late("the host never answered the pick", kBoundMs);
            return;
        }
        if (CurrentArm() == Arm::Forged)
            return JudgeAnswer(Kind().host, "the forged out-of-reach pick was refused and the copy shows the host's name");
        if (CurrentArm() == Arm::Record) {
            // The host's re-published record rides the record lane, which applies its park at a bounded rate: the copy
            // takes the host's name some frames after the word. A host that took the forged name says FAIL itself.
            std::wstring have;
            if (ReadName(Copy(), have) && have != Kind().host) {
                Late("the host's re-published record never reached the copy", kBoundMs);
                return;
            }
            return JudgeAnswer(Kind().host, "the forged record's picture was kept out on the host and the copy shows the host's name");
        }
        return JudgeAnswer(Kind().pick, "the client's pick was asked of the host, written there and shown on the copy");
    case CSt::Finished:
        return;
    }
}

void ClientOnDisconnect() {
    if (g_walk) coop::director::CancelBackgroundWalk(*g_walk);
    g_walk.reset();
}

}  // namespace coop::dev::picture_drill::detail
