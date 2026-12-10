// coop/dev/picture_drill_shown.cpp -- the client's judgement of what its copies of the host's painted pieces show (the cross and join
// arms): a copy shows the texture its store holds for the row of the name the host's piece holds, and that row's id is the one the
// host announced. See coop/dev/picture_drill.h.
//
// Each piece is read when its picture has landed (the store holds the id) and the gate's repaint queue is empty, so the paint that
// puts the texture on the copy has run: the event is the landing, never a clock. A piece that shows any other texture then is a FAIL
// at once; a bound only says INVALID, and only for a picture that never lands.

#include "picture_drill_detail.h"

#include "coop/object_content/kinds/custom_picture_dev.h"

#include "ue_wrap/actors/picture_pieces.h"

#include <cstdio>
#include <string>

namespace coop::dev::picture_drill::detail {

namespace CPD = coop::object_content::custom_picture::dev;
namespace PP  = ue_wrap::picture_pieces;

namespace {

uint64_t g_since = 0;   // when the judgement began: a picture that has not landed a bound later is INVALID
uint32_t g_said = 0;    // bit i: piece i's line was said

}  // namespace

bool ListOfCopy(void* copy, uint8_t& list) {
    PP::Piece kind = PP::Piece::Poster;
    ue_wrap::main_gamemode_pictures::List l = ue_wrap::main_gamemode_pictures::List::Posters;
    if (!PP::PieceOf(copy, kind) || !PP::ListOf(copy, kind, l)) return false;
    list = static_cast<uint8_t>(l);
    return true;
}

Shows ShowsHeld(void* copy, const std::array<uint8_t, 32>& id, char (&why)[160]) {
    why[0] = '\0';
    if (!CPD::Held(id) || CPD::RepaintsQueued() != 0) return Shows::Wait;
    void* tex = nullptr;
    void* const held = CPD::HeldTexture(id);
    if (!PP::ReadTexture(copy, tex)) {
        std::snprintf(why, sizeof(why), "its material does not read");
        return Shows::No;
    }
    if (!held || tex != held) {
        std::snprintf(why, sizeof(why), "it shows texture %p, the store holds %p", tex, held);
        return Shows::No;
    }
    return Shows::Yes;
}

void JudgePieces(uint32_t count) {
    if (g_since == 0) g_since = Now();
    uint32_t shown = 0;
    for (uint32_t i = 0; i < count; ++i) {
        const uint32_t word = DataWordAt(i);
        void* const copy = PieceOf(EidOfWord(word));
        std::wstring name;
        uint8_t list = 0;
        CPD::Row row;
        if (!copy || !ReadName(copy, name) || NameHash(name) != HashOfWord(word) || !ListOfCopy(copy, list) ||
            !CPD::RowOf(list, name, row))
            continue;   // not bound, not named, or its row not here yet
        if (!IdMatches(IdWordAt(i), row.id))
            return Fail("piece %u (eid %u, '%ls'): the row's id is not the one the host announced", i, EidOfWord(word), name.c_str());
        char why[160];
        const Shows s = ShowsHeld(copy, row.id, why);
        if (s == Shows::Wait) continue;
        if (s == Shows::No) return Fail("piece %u (eid %u, '%ls', list %u) landed and shows another texture: %s", i, EidOfWord(word), name.c_str(), static_cast<unsigned>(list), why);
        ++shown;
        if ((g_said & (1u << i)) == 0) {
            g_said |= 1u << i;
            Fact("piece %u (eid %u, '%ls', list %u) shows the texture its store holds for the host's id", i, EidOfWord(word), name.c_str(), static_cast<unsigned>(list));
        }
    }
    if (shown == count) return Pass("every piece the host painted shows the texture its store holds for the id the host announced");
    if (Now() - g_since > kBoundMs) Invalid("a picture never landed on its copy (%u of %u pieces show theirs)", shown, count);
}

}  // namespace coop::dev::picture_drill::detail
