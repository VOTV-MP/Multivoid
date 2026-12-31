// coop/dev/picture_drill_shown.cpp -- the client's judgement of what its copies of the host's painted pieces show (the cross and join
// arms): a copy shows the texture its store holds for the row of the name the host's piece holds, and that row's id is the one the
// host announced. See coop/dev/picture_drill.h.
//
// The event is the paint of the copy: a script-gate POST watch on the six paint rows (the mechanism the drill's importAssets watch
// uses). At the POST of a copy's paint the gate has run under the name the copy holds, so a held picture's piece that shows any
// other texture then is a FAIL, said at once. A piece whose picture has not landed, whose row is not here or whose material does
// not read yet says nothing: the gate repaints it when its picture lands, and that paint is the next POST. A bound only says
// INVALID, for a picture that never lands. Once every piece shows its picture, each one's pixels are judged too
// (picture_drill_pixels.cpp), and nothing is passed or gone on from until they are.

#include "picture_drill_detail.h"

#include "coop/custom_picture/custom_picture_dev.h"
#include "coop/props/prop_act_state.h"

#include "ue_wrap/actors/picture_pieces.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/script_gate.h"

#include <algorithm>
#include <string>
#include <vector>

namespace coop::dev::picture_drill::detail {

namespace CPD = coop::custom_picture::dev;
namespace PP  = ue_wrap::picture_pieces;
namespace SG  = ue_wrap::script_gate;

namespace {

constexpr int kTagBase = 0x50445300;   // 'PDS' and the piece kind's number

bool g_armed = false;
uint32_t g_count = 0;   // the pieces the host named; 0 until the judgement began
uint32_t g_shown = 0;   // bit i: piece i shows the texture its store holds
uint64_t g_since = 0;   // when the judgement began: a picture that has not landed a bound later is INVALID
// The refresh arms' second look: the one piece, against the piece word and the id word the host sent after its refresh.
bool g_first = false;    // the first look is done: the piece showed the texture its store held
bool g_decided = false;  // the two-life arms: the second life's counts are decided
bool g_shownSaid = false;   // ...and how long the last picture took is said
uint64_t g_lastShownAt = 0;
bool g_second = false;
uint32_t g_word2 = 0, g_idw2 = 0;

// Why piece i last waited (0 none): a Fact says it once per change, so a look that never finishes shows where each piece stands
// without a line per event. Cleared when a look begins.
constexpr uint32_t kWhyPieces = 32;
enum Why : uint8_t { kNoWait, kNoCopy, kNotUnderName, kNotReplaced, kNotLanded, kNoMaterial, kOtherTexture };
uint8_t g_why[kWhyPieces] = {};
CPD::Row g_rows[kWhyPieces];   // the row each shown piece was judged to show

bool NewWhy(uint32_t i, Why why) {
    if (i >= kWhyPieces || g_why[i] == why) return false;
    g_why[i] = why;
    return true;
}

uint32_t Popcount(uint32_t v) {
    uint32_t n = 0;
    for (; v; v &= v - 1) ++n;
    return n;
}

// ---- the family's writes on this client's copies (prop_act_state's write seam) ----

constexpr uint8_t kNameKind = 18;   // the state kind of the picture name family

struct Written {
    void* copy;
    std::wstring name;
    bool beforeRow = false;   // a name was written on this copy before its row was in the table
};
std::vector<Written> g_written;   // the last name written on each copy; the drill's copies are a handful
bool g_writeArmed = false;

void OnWrite(void* prop, uint8_t kind, const uint8_t* bytes, uint8_t len, bool) {
    if (kind != kNameKind) return;
    std::wstring name;
    for (uint8_t i = 0; i < len; ++i) name.push_back(static_cast<wchar_t>(bytes[i]));
    uint8_t list = 0;
    CPD::Row row;
    const bool early = !name.empty() && ListOfCopy(prop, list) && !CPD::RowOf(list, name, row);
    for (Written& w : g_written) {
        if (w.copy != prop) continue;
        w.name = name;
        w.beforeRow = w.beforeRow || early;
        return;
    }
    if (g_written.size() < 64) g_written.push_back({prop, name, early});
}

// The join arm's pieces come from the host's saved world, which the joiner's blob load already names, so the name-before-row path
// cannot run there: the count is said as a fact and decides nothing.
void SayJoinCoverage() {
    uint32_t early = 0;
    for (const Written& w : g_written)
        if (w.beforeRow) ++early;
    Fact("join coverage: %u copies took their name before their row", early);
}

// Which of the host's fixtures a shown picture is: in the second look of hostrefresh the host wrote its file again.
int Variant() { return g_second && CurrentArm() == Arm::Hostrefresh ? 1 : 0; }

// The pixels of every shown piece's picture, asked as a piece shows and again each tick until the store's file is written.
// False while one waits for that file, or once a verdict is said.
bool ShownPixelsRight() {
    for (uint32_t i = 0; i < g_count && i < kWhyPieces; ++i)
        if ((g_shown & (1u << i)) != 0 && !PixelsRight(g_rows[i], Variant())) return false;
    return true;
}

void Settle() {
    if (Ended() || !g_count || Popcount(g_shown) != g_count) return;
    if (!ShownPixelsRight()) return;   // asked again each tick by JudgeTick
    if (CurrentArm() == Arm::Join) SayJoinCoverage();
    if (IsRefreshArm() && !g_second) {
        g_first = true;   // the first look of a refresh arm is no verdict: the client's tick goes on to the refresh
        return;
    }
    if (g_second && CurrentArm() == Arm::Clientrefresh) return;   // its verdict follows the client's own import (SecondLookDone)
    if (IsTwoLifeArm()) {
        if (!g_decided) {
            g_first = true;   // the first life goes on to its store; the second to its moment of decision
            return;
        }
        if (!g_shownSaid)
            Fact("C2: the last picture showed %llu ms after the first row",
                 static_cast<unsigned long long>(g_lastShownAt - FirstRowAt()));
        g_shownSaid = true;
        return TwoLifeAllShown();   // the two-life arms' ending is picture_drill_twolife.cpp's
    }
    Pass(g_second ? "the piece shows the texture its store holds for the id the host announced after its refresh"
                  : "every piece the host painted shows the texture its store holds for the id the host announced");
}

// Judges piece `i`, whose copy is `copy`. `atPaint`: this is the POST of the copy's paint, so another texture is a FAIL; else (the
// judgement's start) a piece that shows its picture is counted and any other waits for its next paint.
void JudgeCopy(uint32_t i, void* copy, bool atPaint) {
    if (Ended()) return;
    const uint32_t word = g_second ? g_word2 : DataWordAt(i);
    const uint32_t idWord = g_second ? g_idw2 : IdWordAt(i);
    std::wstring name;
    uint8_t list = 0;
    CPD::Row row;
    // A copy the gate has indexed holds the host's name there. One it has not (its paint never passed the gate: the red of the join arm)
    // holds it in its `filename`, which no swap has touched.
    // The host's name reached this copy through the family's write, its picture landed, and this paint is under another name: the
    // copy does not name the picture. Only a write that ran with the host's name arms it, so a copy the name has not reached yet is
    // the bound's INVALID, never a FAIL.
    std::wstring wrote;
    if (atPaint && WroteName(copy, wrote) && NameHash(wrote) == HashOfWord(word)) {
        std::wstring under;
        if (!CPD::Gated(copy, under)) ReadName(copy, under);
        if (NameHash(under) != HashOfWord(word) && ListOfCopy(copy, list) && CPD::RowOf(list, wrote, row) && CPD::Held(row.id))
            return Fail("piece %u (eid %u, '%ls'): the picture landed and the copy does not name it: its paint is under '%ls'", i,
                        EidOfWord(word), wrote.c_str(), under.c_str());
    }
    const bool gated = CPD::Gated(copy, name);
    if ((!gated && !ReadName(copy, name)) || NameHash(name) != HashOfWord(word) || !ListOfCopy(copy, list) || !CPD::RowOf(list, name, row)) {
        // not under the host's name, or its row not here yet
        if (NewWhy(i, kNotUnderName))
            Fact("piece %u (eid %u) waits: its copy is not under the host's name '%ls' with a row here (%s)", i, EidOfWord(word), name.c_str(),
                 gated ? "the gate indexed it" : "the gate has not indexed it");
        return;
    }
    if (g_second && IdMatches(IdWordAt(i), row.id) && !IdMatches(idWord, row.id)) {   // the row the refresh replaces: not replaced yet
        if (NewWhy(i, kNotReplaced)) Fact("piece %u (eid %u, '%ls') waits: the row the refresh replaces is not replaced yet", i, EidOfWord(word), name.c_str());
        return;
    }
    if (!IdMatches(idWord, row.id))
        return Fail("piece %u (eid %u, '%ls'): the row's id is not the one the host announced", i, EidOfWord(word), name.c_str());
    void* const held = CPD::HeldTexture(row.id);
    void* tex = nullptr;
    if (!held) {   // the picture has not landed
        if (NewWhy(i, kNotLanded)) Fact("piece %u (eid %u, '%ls') waits: its picture has not landed", i, EidOfWord(word), name.c_str());
        return;
    }
    if (!gated) {
        // The picture landed and the copy's paint is no paint the gate saw: a gate that repaints what lands knows nothing of it, so
        // none is owed, and the copy shows whatever the game's own lookup of the host's name found in this client's own list.
        PP::ReadTexture(copy, tex);
        return Fail("piece %u (eid %u, '%ls', list %u): the picture landed but the copy's paint never passed the gate -- it shows texture %p "
                    "(this client's own file of that name: %p), the store holds %p",
                    i, EidOfWord(word), name.c_str(), static_cast<unsigned>(list), tex,
                    ue_wrap::main_gamemode_pictures::TextureOf(static_cast<ue_wrap::main_gamemode_pictures::List>(list),
                                                               ue_wrap::fname_utils::StringToFName(name)),
                    held);
    }
    if (!PP::ReadTexture(copy, tex)) {   // the copy has no material yet
        if (NewWhy(i, kNoMaterial)) Fact("piece %u (eid %u, '%ls') waits: its copy has no material that reads", i, EidOfWord(word), name.c_str());
        return;
    }
    if (tex != held) {
        if (atPaint)
            Fail("piece %u (eid %u, '%ls', list %u) landed and shows another texture: it shows texture %p, the store holds %p", i,
                 EidOfWord(word), name.c_str(), static_cast<unsigned>(list), tex, held);
        else if (NewWhy(i, kOtherTexture))
            Fact("piece %u (eid %u, '%ls') waits: it shows texture %p, the store holds %p -- the next paint of it is judged", i, EidOfWord(word),
                 name.c_str(), tex, held);
        return;
    }
    if (i < kWhyPieces) g_rows[i] = row;
    if ((g_shown & (1u << i)) == 0) {
        g_shown |= 1u << i;
        g_lastShownAt = Now();
        Fact("piece %u (eid %u, '%ls', list %u) shows the texture its store holds for the host's id", i, EidOfWord(word), name.c_str(),
             static_cast<unsigned>(list));
        PixelsRight(row, Variant());   // a wrong texel ends the run now; a file not yet written is asked for again each tick
    }
}

// A picture landed (the lane's event, after its own handling): each piece is judged again. A gated copy whose picture landed is
// repainted by the gate and judged at that paint's POST; one the gate never saw cannot be, so it is judged here.
void OnLaneEvent(CPD::Event e, const char*) {
    if (e != CPD::Event::Held || !g_count || Ended()) return;
    for (uint32_t i = 0; i < g_count; ++i)
        if (void* const copy = PieceOf(EidOfWord(g_second ? g_word2 : DataWordAt(i)))) JudgeCopy(i, copy, false);
    Settle();
}

void OnPaintPost(const SG::Call& c) {
    if (g_count == 0 || !c.object) return;
    for (uint32_t i = 0; i < g_count; ++i) {
        if (PieceOf(EidOfWord(DataWordAt(i))) != c.object) continue;
        JudgeCopy(i, c.object, true);
        break;
    }
    Settle();
}

}  // namespace

void ArmWriteWatch() {
    if (g_writeArmed) return;
    g_writeArmed = true;
    coop::prop_act_state::dev::SetOnWrite(&OnWrite);
}

bool WroteName(void* copy, std::wstring& name) {
    for (const Written& w : g_written) {
        if (w.copy != copy) continue;
        name = w.name;
        return true;
    }
    return false;
}

bool ListOfCopy(void* copy, uint8_t& list) {
    PP::Piece kind = PP::Piece::Poster;
    ue_wrap::main_gamemode_pictures::List l = ue_wrap::main_gamemode_pictures::List::Posters;
    if (!PP::PieceOf(copy, kind) || !PP::ListOf(copy, kind, l)) return false;
    list = static_cast<uint8_t>(l);
    return true;
}

void ArmPaintWatch() {
    if (g_armed) return;
    g_armed = true;
    CPD::Watch(&OnLaneEvent);
    for (size_t i = 0; i < PP::kPieceCount; ++i)
        if (!SG::WatchName(PP::PaintRow(static_cast<PP::Piece>(i)), kTagBase + static_cast<int>(i), nullptr, &OnPaintPost))
            UE_LOGE("picture drill: the watch on piece kind %zu's paint was refused -- its copies cannot be judged", i);
}

bool PaintWatchReady() {
    for (size_t i = 0; i < PP::kPieceCount; ++i) {
        const auto& row = PP::PaintRow(static_cast<PP::Piece>(i));
        if (!SG::NameWatchLive(row, kTagBase + static_cast<int>(i)))
            return false;
    }
    return true;
}

void JudgeBegin() {
    g_count = DataCount();
    // The two-life arms judge the three pieces; cached's fourth holds a picture this PC never had and is judged apart.
    if (IsTwoLifeArm()) g_count = std::min<uint32_t>(g_count, fixture::kPerList);
    g_since = Now();
    for (uint8_t& w : g_why) w = kNoWait;
    Fact("first look began: the host named %u piece(s)", g_count);
    for (uint32_t i = 0; i < g_count; ++i) {
        if (void* const copy = PieceOf(EidOfWord(DataWordAt(i)))) JudgeCopy(i, copy, false);
        else if (NewWhy(i, kNoCopy)) Fact("piece %u (eid %u) waits: no copy of it is bound here yet", i, EidOfWord(DataWordAt(i)));
    }
    // The birth arm: the host sent its word after this client said its copy was bound, and the host's tells of the new piece (its
    // birth drain and its paint's POST) went before that, on the one ordered stream. A copy that is here and does not name the host's
    // picture at its word was never told it.
    if (CurrentArm() == Arm::Birth && !Ended()) {
        for (uint32_t i = 0; i < g_count; ++i) {
            void* const copy = PieceOf(EidOfWord(DataWordAt(i)));
            std::wstring name;
            if (!copy || (!CPD::Gated(copy, name) && !ReadName(copy, name))) continue;
            if (NameHash(name) != HashOfWord(DataWordAt(i)))
                return Fail("piece %u (eid %u): the host's word came after its tells and the copy born with a name does not name the host's "
                            "picture (it names '%ls')", i, EidOfWord(DataWordAt(i)), name.c_str());
        }
    }
    Settle();
}

void JudgeTick() {
    if (Ended() || !g_count) return;
    ShownPixelsRight();   // a shown piece's file that was not written when it showed
    if (Ended()) return;
    if (Popcount(g_shown) == g_count) return Settle();   // held for the pixels, which have their own bound
    if (Now() - g_since > kBoundMs)
        Invalid("a picture never landed on its copy (%u of %u pieces show theirs)", Popcount(g_shown), g_count);
}

bool FirstLookDone() { return g_first; }

bool SecondLookDone() { return g_second && g_count && Popcount(g_shown) == g_count && ShownPixelsRight(); }

void JudgeDecided() {
    g_decided = true;
    Settle();
}

uint64_t LastShownAt() { return g_lastShownAt; }

void JudgeSecond() {
    g_word2 = DataWordAt(g_count);
    g_idw2 = IdWordAt(g_count);
    g_second = true;
    g_shown = 0;
    for (uint8_t& w : g_why) w = kNoWait;
    g_since = Now();   // the second look has its own bound
    for (uint32_t i = 0; i < g_count; ++i)
        if (void* const copy = PieceOf(EidOfWord(g_word2))) JudgeCopy(i, copy, false);
    Settle();
}

}  // namespace coop::dev::picture_drill::detail
