// coop/dev/picture_drill_shown.cpp -- the client's judgement of what its copies of the host's painted pieces show (the cross and join
// arms): a copy shows the texture its store holds for the row of the name the host's piece holds, and that row's id is the one the
// host announced. See coop/dev/picture_drill.h.
//
// The event is the paint of the copy: a script-gate POST watch on the six paint rows (the mechanism the drill's importAssets watch
// uses). At the POST of a copy's paint the gate has run under the name the copy holds, so a held picture's piece that shows any
// other texture then is a FAIL, said at once. A piece whose picture has not landed, whose row is not here or whose material does
// not read yet says nothing: the gate repaints it when its picture lands, and that paint is the next POST. A bound only says
// INVALID, for a picture that never lands.

#include "picture_drill_detail.h"

#include "coop/object_content/kinds/custom_picture_dev.h"

#include "ue_wrap/actors/picture_pieces.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/script_gate.h"

#include <string>

namespace coop::dev::picture_drill::detail {

namespace CPD = coop::object_content::custom_picture::dev;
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
bool g_second = false;
uint32_t g_word2 = 0, g_idw2 = 0;

uint32_t Popcount(uint32_t v) {
    uint32_t n = 0;
    for (; v; v &= v - 1) ++n;
    return n;
}

void Settle() {
    if (Ended() || !g_count || Popcount(g_shown) != g_count) return;
    if (IsRefreshArm() && !g_second) {
        g_first = true;   // the first look of a refresh arm is no verdict: the client's tick goes on to the refresh
        return;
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
    if (!CPD::Gated(copy, name) || NameHash(name) != HashOfWord(word) || !ListOfCopy(copy, list) || !CPD::RowOf(list, name, row))
        return;   // not through the gate under the host's name, or its row not here yet
    if (g_second && IdMatches(IdWordAt(i), row.id) && !IdMatches(idWord, row.id)) return;   // the row the refresh replaces: not replaced yet
    if (!IdMatches(idWord, row.id))
        return Fail("piece %u (eid %u, '%ls'): the row's id is not the one the host announced", i, EidOfWord(word), name.c_str());
    void* const held = CPD::HeldTexture(row.id);
    void* tex = nullptr;
    if (!held || !PP::ReadTexture(copy, tex)) return;   // the picture has not landed, or the copy has no material yet
    if (tex != held) {
        if (atPaint)
            Fail("piece %u (eid %u, '%ls', list %u) landed and shows another texture: it shows texture %p, the store holds %p", i,
                 EidOfWord(word), name.c_str(), static_cast<unsigned>(list), tex, held);
        return;
    }
    if ((g_shown & (1u << i)) == 0) {
        g_shown |= 1u << i;
        Fact("piece %u (eid %u, '%ls', list %u) shows the texture its store holds for the host's id", i, EidOfWord(word), name.c_str(),
             static_cast<unsigned>(list));
    }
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
    for (size_t i = 0; i < PP::kPieceCount; ++i)
        if (!SG::WatchName(PP::PaintRow(static_cast<PP::Piece>(i)), kTagBase + static_cast<int>(i), nullptr, &OnPaintPost))
            UE_LOGE("picture drill: the watch on piece kind %zu's paint was refused -- its copies cannot be judged", i);
}

bool PaintWatchReady() {
    SG::ResolvePendingNames();
    for (size_t i = 0; i < PP::kPieceCount; ++i) {
        const auto& row = PP::PaintRow(static_cast<PP::Piece>(i));
        if (!SG::NameWatchSettled(row, kTagBase + static_cast<int>(i)) || !SG::NameWatchLive(row, kTagBase + static_cast<int>(i)))
            return false;
    }
    return true;
}

void JudgeBegin() {
    g_count = DataCount();
    g_since = Now();
    for (uint32_t i = 0; i < g_count; ++i)
        if (void* const copy = PieceOf(EidOfWord(DataWordAt(i)))) JudgeCopy(i, copy, false);
    Settle();
}

void JudgeTick() {
    if (!Ended() && g_count && Now() - g_since > kBoundMs)
        Invalid("a picture never landed on its copy (%u of %u pieces show theirs)", Popcount(g_shown), g_count);
}

bool FirstLookDone() { return g_first; }

void JudgeSecond() {
    g_word2 = DataWordAt(g_count);
    g_idw2 = IdWordAt(g_count);
    g_second = true;
    g_shown = 0;
    g_since = Now();   // the second look has its own bound
    for (uint32_t i = 0; i < g_count; ++i)
        if (void* const copy = PieceOf(EidOfWord(g_word2))) JudgeCopy(i, copy, false);
    Settle();
}

}  // namespace coop::dev::picture_drill::detail
