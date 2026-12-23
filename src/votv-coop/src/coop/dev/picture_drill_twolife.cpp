// coop/dev/picture_drill_twolife.cpp -- the client's half of the arms that come back to a server (rejoin, cached, damaged). The
// first life shows the host's three pictures, waits until its store keeps all three and says the line the rig kills it on
// ("rig: MARK picture-kept"); damaged first turns one byte of a kept file. The second life, a new process on the same PC, is
// judged at one moment: every row the host announced is in and coop/content_fetch is Quiet, after which what is held and what
// was asked cannot change. FAIL is said there; PASS follows at the paint of the last piece, in cached only after Settings'
// Clear has emptied the store (picture_drill_clear.cpp). A bound only says INVALID. See coop/dev/picture_drill.h.

#include "picture_drill_detail.h"

#include "coop/content_fetch/content_fetch.h"
#include "coop/content_store/content_store.h"
#include "coop/custom_picture/custom_picture_dev.h"
#include "coop/dev/drill_marker.h"
#include "coop/net/session.h"

#include "ue_wrap/actors/picture_pieces.h"
#include "ue_wrap/core/log.h"

#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>

namespace coop::dev::picture_drill::detail {

namespace CPD = coop::custom_picture::dev;
namespace CF  = coop::content_fetch;
namespace CS  = coop::content_store;
namespace DM  = coop::dev::drill_marker;
namespace PP  = ue_wrap::picture_pieces;

namespace {

uint64_t g_firstRowAt = 0;   // when this client first held a row of the host's table
uint64_t g_since = 0;        // when this life's wait for its own moment began
bool g_decided = false;      // the second life's counts are said
bool g_clearing = false;     // cached: every copy shows its picture, and Settings' Clear is being pressed

uint8_t HList() { return static_cast<uint8_t>(ue_wrap::main_gamemode_pictures::List::PicsH); }

// One byte in the middle of the file turned over, so it no longer hashes to its name.
bool TurnOneByte(const std::filesystem::path& file) {
    std::fstream f(file, std::ios::binary | std::ios::in | std::ios::out);
    if (!f) return false;
    f.seekg(0, std::ios::end);
    const std::streamoff size = f.tellg();
    if (size <= 0) return false;
    char byte = 0;
    f.seekg(size / 2);
    f.read(&byte, 1);
    byte = static_cast<char>(byte ^ 0xFF);
    f.seekp(size / 2);
    f.write(&byte, 1);
    f.flush();
    return f.good();
}

// The first life's end: the three files stand and nothing is left to write. False: not yet.
bool FirstLife(coop::net::Session& s) {
    if (CS::Current().writes != 0) return false;
    std::filesystem::path files[fixture::kPerList];
    for (int n = 0; n < fixture::kPerList; ++n) {
        CPD::Row row;
        if (!FixtureRow(HList(), n, row)) return false;
        files[n] = CS::KeptFile(row.id);
        if (files[n].empty()) return false;
    }
    if (CurrentArm() == Arm::Damaged) {
        if (!TurnOneByte(files[0])) {
            Invalid("picture 0's kept file could not be damaged");
            return true;
        }
        Fact("turned one byte in the middle of picture 0's kept file");
    }
    DM::Send(s, DM::Tag::kPicture, kKept);
    Fact("the store keeps the three pictures; C2: the last one showed %llu ms after the first row",
         static_cast<unsigned long long>(LastShownAt() - g_firstRowAt));
    UE_LOGI("rig: MARK picture-kept");
    return true;
}

// The second life's moment: every piece's row is here under the id the host announced, cached's fourth copy has been through the
// gate, and nothing is left to do. False: not yet.
bool AllIn() {
    const uint32_t pieces = DataCount();
    if (pieces < fixture::kPerList) return false;
    for (uint32_t i = 0; i < pieces; ++i) {
        CPD::Row row;
        if (!FixtureRow(HList(), static_cast<int>(i), row) || !IdMatches(IdWordAt(i), row.id)) return false;
    }
    if (CurrentArm() == Arm::Cached) {
        if (pieces <= fixture::kPerList) return false;
        const uint32_t word = DataWordAt(fixture::kPerList);
        void* const fourth = PieceOf(EidOfWord(word));
        std::wstring under;
        if (!fourth || !CPD::Gated(fourth, under) || NameHash(under) != HashOfWord(word)) return false;
    }
    return CF::Quiet();
}

// cached's fourth piece: its picture was never on this PC and nothing may be downloaded, so it is not held and the piece
// shows no picture: no material of its own, or the class default. False after a FAIL.
bool FourthShowsNothing() {
    CPD::Row row;
    if (FixtureRow(HList(), fixture::kPerList, row) && CPD::Held(row.id)) {
        Fail("the fourth picture is held though this PC never had it and nothing may be downloaded");
        return false;
    }
    void* const fourth = PieceOf(EidOfWord(DataWordAt(fixture::kPerList)));
    void* tex = nullptr;
    void* def = nullptr;
    const bool painted = PP::ReadTexture(fourth, tex);
    if (painted) PP::DefaultTexture(fourth, def);   // a default that does not read is null, as the gate writes it
    Fact("the fourth piece: %s, texture %p, the class default %p, the gate's last decision: %s",
         painted ? "a material of its own" : "no material of its own", tex, def, CPD::LastGateDecision(fourth));
    if (painted && tex != def) {
        Fail("the fourth piece shows a texture (%p) that is not the class default (%p)", tex, def);
        return false;
    }
    return true;
}

void Decide() {
    uint32_t held = 0;
    for (int n = 0; n < fixture::kPerList; ++n) {
        CPD::Row row;
        if (FixtureRow(HList(), n, row) && CPD::Held(row.id)) ++held;
    }
    const uint32_t asks = CPD::WantsSent();
    const uint32_t misses = CS::Current().hashMisses;
    Fact("back on the server, nothing left to do: %u Want(s) sent, %u of 3 held, %u kept file(s) that did not hash", asks, held, misses);
    if (CurrentArm() == Arm::Damaged) {
        if (asks != 1 || held != fixture::kPerList || misses != 1)
            return Fail("the damaged file: 1 Want, 3 held and 1 file that did not hash were due, got %u, %u and %u", asks, held, misses);
    } else if (asks != 0 || held != fixture::kPerList) {
        return Fail("what this PC kept: 0 Wants and 3 held were due, got %u and %u", asks, held);
    }
    if (CurrentArm() == Arm::Cached && !FourthShowsNothing()) return;
    g_decided = true;
    JudgeDecided();   // the PASS: now when every piece shows its picture, else at the last one's paint
}

}  // namespace

void TwoLifeSeeRows() {
    if (g_firstRowAt == 0 && CPD::RowCount() > 0) g_firstRowAt = Now();
}

uint64_t FirstRowAt() { return g_firstRowAt; }

bool TwoLifeTick(coop::net::Session& s) {
    if (Ended()) return true;
    if (Life() == 1) {
        if (!FirstLookDone()) {   // each piece is judged at the POST of its copy's paint
            JudgeTick();
            return false;
        }
        if (g_since == 0) g_since = Now();
        if (FirstLife(s)) return true;
        if (Now() - g_since > kBoundMs) Invalid("the store never kept the three pictures");
        return false;
    }
    if (g_clearing) {
        ClearTick();
        return Ended();
    }
    if (g_decided) {
        JudgeTick();
        return false;
    }
    if (g_since == 0) g_since = Now();
    if (AllIn()) Decide();
    else if (Now() - g_since > kBoundMs) Invalid("the rows never all came, or the reads and asks never ended");
    return Ended();
}

void TwoLifeAllShown() {
    if (g_clearing || Ended()) return;
    if (CurrentArm() != Arm::Cached)
        return Pass("back on the server: what was asked and held is as the arm says, and every copy shows its picture");
    g_clearing = true;
    ClearBegin();
}

// The damaged arm leaves no damaged file for a later run to meet: under the hash red its own turned byte still stands, and a
// later host of the same process id would offer the same id.
void TwoLifeEnd() {
    ClearEnd();
    if (CurrentArm() != Arm::Damaged) return;
    CPD::Row row;
    if (!FixtureRow(HList(), 0, row)) return;
    const std::filesystem::path file = CS::KeptFile(row.id);
    if (file.empty()) return;
    std::error_code ec;
    if (std::filesystem::remove(file, ec)) Fact("removed picture 0's kept file, which this arm had damaged");
}

}  // namespace coop::dev::picture_drill::detail
