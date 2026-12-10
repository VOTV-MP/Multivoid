// coop/dev/picture_drill_hostile.cpp -- the picture drill's hostile arm, the client's half: the host forges the one thing the
// picture_forge knob names (coop/object_content/kinds/custom_picture_forge.cpp) and this client says PASS at the refusal that forged
// thing meets, FAIL at the event where it is applied. Every verdict is said inside the lane's own event (custom_picture_dev.h Watch),
// never on a tick; the tick only runs the bound (INVALID) and, for the ids forge, tells the host that its pieces are in. See
// coop/dev/picture_drill.h.
//   begin   the host streams a picture this client never asked for: refused at admit, nothing decoded or made
//   wrongid the bytes answering a row's id hash to another id: refused, the id tombstoned
//   ihdr, bomb, filter  a PNG with a side of 2048, an inflate past its header, a filter byte of 5: refused at the walk or the decode
//   rows    300 rows beyond the real one: the table never passes 256 (the rows past it replace an unreferenced one or are refused)
//   ids     40 pictures for 40 pieces that name them: at most 32 held, the 33rd refused, or taking the place of a held one no piece
//           shows (an eviction of one a piece still shows is the FAIL), never one more

#include "picture_drill_detail.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_marker.h"
#include "coop/net/session.h"
#include "coop/object_content/kinds/custom_picture_dev.h"

#include <cstdio>
#include <cstring>
#include <string>

namespace coop::dev::picture_drill::detail {

namespace CPD = coop::object_content::custom_picture::dev;
namespace DM  = coop::dev::drill_marker;
namespace MGP = ue_wrap::main_gamemode_pictures;

namespace {

uint32_t g_rows = 0;      // the rows taken or turned away since the arm
uint32_t g_evicted = 0;   // of them, those that took the place of an unreferenced row
uint32_t g_refused = 0;   // and those turned away
bool g_told = false;      // the ids forge: the host knows its pieces are in
uint64_t g_since = 0;     // the bound's start

// The text the refusal of each forged thing says (a fragment of the rule or tally line, which the lane's own events carry).
const char* RefusalOf(Forge f) {
    switch (f) {
    case Forge::Begin: return "no ask of this peer's answers";
    case Forge::Wrongid: return "hash to the id asked for";
    case Forge::Ihdr: return "1 to 1024";
    case Forge::Bomb: return "inflates to more than";
    case Forge::Filter: return "filter byte is over 4";
    default: return "";
    }
}

bool Says(const char* what, const char* fragment) { return what && std::strstr(what, fragment) != nullptr; }

// The ids arm's second allowed end: the store dropped a held picture to hold the next. Allowed only for an id no piece shows. The
// pieces are read through their own `filename` (the forged-name pieces and the one after them, element ids consecutive from the
// host's range word), not through the gate's index, so a piece the index lost still counts as showing it. `laneSays` is the lane's
// own probe answer for the dropped id ("referenced" or "unreferenced").
void JudgeEviction(const char* laneSays) {
    CPD::Id id{};
    bool laneReferenced = false;
    if (!CPD::LastEvicted(id, laneReferenced) || DataCount() < 1) return Invalid("an eviction came with no id read or before the host's pieces were named");
    char hex[17];
    for (size_t b = 0; b < 8; ++b) std::snprintf(hex + b * 2, 3, "%02x", static_cast<unsigned>(id[b]));
    const uint32_t first = EidOfWord(DataWordAt(0));
    for (uint32_t k = 0; k <= CPD::kForgedIds; ++k) {
        void* const copy = PieceOf(first + k);
        std::wstring name, gated;
        uint8_t list = 0;
        CPD::Row row;
        if (!copy || !ReadName(copy, name) || !ListOfCopy(copy, list) || !CPD::RowOf(list, name, row) || row.id != id) continue;
        const bool indexed = CPD::Gated(copy, gated);
        return Fail("a held picture a piece still shows was evicted: id %s, shown by piece %u (eid %u, '%ls'; the gate's index: %ls); the "
                    "lane's probe called it %s",
                    hex, k, first + k, name.c_str(), indexed ? gated.c_str() : L"no entry", laneSays);
    }
    if (laneReferenced) return Fail("the store evicted id %s, which its own probe calls referenced", hex);
    if (CPD::HeldCount() != CPD::kHeldBound) return Fail("a picture was evicted with %zu held after it, not %zu", CPD::HeldCount(), CPD::kHeldBound);
    Fact("evicted id %s, which no piece shows (the lane's probe: %s)", hex, laneSays);
    Pass("the picture past the 32nd took the place of one no piece shows, and the store holds 32");
}

void OnEvent(CPD::Event e, const char* what) {
    if (Ended()) return;
    const Forge f = CurrentForge();
    const char* const w = what ? what : "";
    if (e == CPD::Event::Held && f == Forge::Rows) {
        // The real fixture's row is sent beside the forged ones and its picture is the arm's own: only a picture a forged row names
        // (an mvforge name, whose bytes nothing backs) held here is an apply.
        for (size_t k = 0; k < CPD::kForgedRows; ++k) {
            CPD::Row row;
            if (CPD::RowOf(static_cast<uint8_t>(MGP::List::Posters), CPD::ForgedName(k), row) && CPD::Held(row.id))
                return Fail("the forged row '%ls' was applied: a texture was made from it", row.name.c_str());
        }
    } else if (e == CPD::Event::Held && f != Forge::Ids) {
        return Fail("the forged '%s' was applied: a texture was made from it", ForgeName(f));
    }
    switch (f) {
    case Forge::Begin:
        if (e == CPD::Event::Tally && Says(w, RefusalOf(f)))
            return Pass("the picture streamed with no ask was refused at admit and nothing was decoded or made of it");
        if (e == CPD::Event::Failed) return Fail("the picture streamed with no ask was admitted (it ended later: %s)", w);
        return;
    case Forge::Wrongid:
    case Forge::Ihdr:
    case Forge::Bomb:
    case Forge::Filter:
        if (e != CPD::Event::Failed) return;
        if (!Says(w, RefusalOf(f))) return Fail("the forged '%s' was refused for another reason: '%s'", ForgeName(f), w);
        return Pass("the forged picture was refused where its fault is (the rule said so) and no texture was made");
    case Forge::Rows:
        if (e != CPD::Event::Row) return;
        ++g_rows;
        if (std::strcmp(w, "evicted") == 0) ++g_evicted;
        if (std::strcmp(w, "full") == 0 || std::strcmp(w, "collides") == 0) ++g_refused;
        if (CPD::RowCount() > CPD::kRowBound)
            return Fail("the table holds %zu rows, past its bound of %zu (after %u rows)", CPD::RowCount(), CPD::kRowBound, g_rows);
        if (g_rows < CPD::kForgedRows + 1) return;
        if (CPD::RowCount() != CPD::kRowBound) return Fail("after %u rows the table holds %zu, not %zu", g_rows, CPD::RowCount(), CPD::kRowBound);
        {
            char said[200];
            std::snprintf(said, sizeof(said), "%u rows came: %u took the place of an unreferenced row, %u were turned away, the table holds %zu",
                          g_rows, g_evicted, g_refused, CPD::RowCount());
            return Pass(said);
        }
    case Forge::Ids:
        if (e == CPD::Event::Held && CPD::HeldCount() > CPD::kHeldBound)
            return Fail("the store holds %zu pictures, past its bound of %zu", CPD::HeldCount(), CPD::kHeldBound);
        if (e == CPD::Event::Evicted) return JudgeEviction(w);
        if (e == CPD::Event::Failed && Says(w, "shown by a piece")) {
            if (CPD::HeldCount() != CPD::kHeldBound) return Fail("a picture was refused with %zu held, not %zu", CPD::HeldCount(), CPD::kHeldBound);
            return Pass("the picture past the 32nd was refused because every held one is shown by a piece, and the store holds 32");
        }
        return;
    case Forge::Off: return;
    }
}

}  // namespace

Forge CurrentForge() {
    static const Forge forge = [] {
        const std::string v = coop::config::ResolveEnum(::coop::config_registry::rows::picture_forge);
        return v == "begin"     ? Forge::Begin
               : v == "wrongid" ? Forge::Wrongid
               : v == "ihdr"    ? Forge::Ihdr
               : v == "bomb"    ? Forge::Bomb
               : v == "filter"  ? Forge::Filter
               : v == "rows"    ? Forge::Rows
               : v == "ids"     ? Forge::Ids
                                : Forge::Off;
    }();
    return forge;
}

const char* ForgeName(Forge f) {
    switch (f) {
    case Forge::Begin: return "begin";
    case Forge::Wrongid: return "wrongid";
    case Forge::Ihdr: return "ihdr";
    case Forge::Bomb: return "bomb";
    case Forge::Filter: return "filter";
    case Forge::Rows: return "rows";
    case Forge::Ids: return "ids";
    case Forge::Off: break;
    }
    return "off";
}

void HostileArm() {
    g_since = Now();
    CPD::Watch(&OnEvent);
    Fact("hostile: the host forges '%s'; this client judges at the lane's refusal or apply event", ForgeName(CurrentForge()));
}

void HostileTick(coop::net::Session& s) {
    if (Ended()) return;
    if (CurrentForge() == Forge::Ids && !g_told) {
        // The 40 pieces' copies are painted through the gate under their forged names before the host announces the rows: each is then
        // referenced, so no held picture is evictable when the 33rd lands.
        // The host's one data word is the range: the first piece's id, and the count in the hash field (the marker ring keeps 32
        // tokens per tag, drill_marker.cpp:15, so a word per piece would not all be here). Piece k is element id first + k.
        if (!PeerSaid(kAllSent) || DataCount() < 1) return;
        const uint32_t range = DataWordAt(0);
        if (HashOfWord(range) != CPD::kForgedIds) return Invalid("the host's range word names %u pieces, not %zu", HashOfWord(range), CPD::kForgedIds);
        for (size_t k = 0; k < CPD::kForgedIds; ++k) {
            void* const copy = PieceOf(EidOfWord(range) + static_cast<uint32_t>(k));
            std::wstring name;
            if (!copy || !CPD::Gated(copy, name) || name != CPD::ForgedName(k)) return;
        }
        DM::Send(s, DM::Tag::kPicture, kPiecesIn);
        g_told = true;
        g_since = Now();   // the bound of the wait for the verdict starts here
        Fact("the %zu forged-name pieces are painted here -- told the host", CPD::kForgedIds);
    }
    if (Now() - g_since > kBoundMs)
        Invalid("the forged '%s' met neither a refusal nor an apply (%u rows, %zu held)", ForgeName(CurrentForge()), g_rows, CPD::HeldCount());
}

}  // namespace coop::dev::picture_drill::detail
