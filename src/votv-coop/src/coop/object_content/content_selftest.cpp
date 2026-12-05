// coop/object_content/content_selftest.cpp -- the un-gated selftest of the object-content lane's pure parts, run once per
// process (shape: coop/net/bulk/bulk_selftest.cpp): the PNG structure walk on pinned bytes, and the revision tables the
// host numbers and a client gates on. The parts that need a session, an object or a link are the drill's.

#include "coop/object_content/content_detail.h"

#include "coop/net/crc32.h"
#include "coop/object_content/formats/png.h"
#include "ue_wrap/core/log.h"

#include <cstring>
#include <mutex>

namespace coop::object_content {
namespace {

using Bytes = std::vector<uint8_t>;
using detail::BoardKey;
namespace S = detail::state;

struct Checker {
    int pass = 0;
    int total = 0;
    void operator()(bool ok, const char* what) {
        ++total;
        if (ok) {
            ++pass;
            return;
        }
        UE_LOGE("object_content selftest FAIL: %s", what);
    }
};

void Be32(Bytes& b, uint32_t v) {
    for (int shift = 24; shift >= 0; shift -= 8) b.push_back(static_cast<uint8_t>(v >> shift));
}

Bytes Chunk(const char (&type)[5], const Bytes& data) {
    Bytes b;
    Be32(b, static_cast<uint32_t>(data.size()));
    for (int i = 0; i < 4; ++i) b.push_back(static_cast<uint8_t>(type[i]));
    b.insert(b.end(), data.begin(), data.end());
    Be32(b, coop::net::Crc32(b.data() + 4, 4 + data.size()));
    return b;
}

Bytes Ihdr(uint32_t w, uint32_t h, uint8_t depth = 8, uint8_t colour = 6, uint8_t interlace = 0) {
    Bytes d;
    Be32(d, w);
    Be32(d, h);
    d.push_back(depth);
    d.push_back(colour);
    d.push_back(0);
    d.push_back(0);
    d.push_back(interlace);
    return Chunk("IHDR", d);
}

void Append(Bytes& to, const Bytes& more) { to.insert(to.end(), more.begin(), more.end()); }

Bytes Png(const Bytes& header, const std::vector<Bytes>& middle) {
    Bytes b = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    Append(b, header);
    for (const Bytes& c : middle) Append(b, c);
    return b;
}

void TestPngWalk(Checker& check) {
    ObjectFacts facts;
    facts.width = 486;
    facts.height = 268;
    facts.boundBytes = 522284;
    const Bytes idat = Chunk("IDAT", Bytes(100, 0x5A));
    const Bytes iend = Chunk("IEND", {});
    const Bytes good = Png(Ihdr(486, 268), {idat, iend});
    auto walk = [&](const Bytes& b) { return formats::WalkPng(b.data(), b.size(), facts); };
    check(walk(good) == FormatResult::Ok, "the game's layout (IHDR, IDAT, IEND) passes");
    check(walk(Png(Ihdr(486, 268), {idat, idat, iend})) == FormatResult::Ok, "a picture split in two IDAT passes");
    Bytes trailing = good;
    trailing.push_back(0);
    check(walk(trailing) == FormatResult::Grammar, "a byte after IEND is refused");
    Bytes badCrc = good;
    badCrc[8 + 25 + 8 + 3] ^= 1;  // a byte inside the IDAT's data
    check(walk(badCrc) == FormatResult::Grammar, "a chunk whose CRC is wrong is refused");
    check(walk(Png(Ihdr(486, 268, 16), {idat, iend})) == FormatResult::AllowList, "another bit depth is outside the layout");
    check(walk(Png(Ihdr(486, 268, 8, 2), {idat, iend})) == FormatResult::AllowList, "another colour type is outside the layout");
    check(walk(Png(Ihdr(486, 268, 8, 6, 1), {idat, iend})) == FormatResult::AllowList, "an interlaced picture is outside the layout");
    check(walk(Png(Ihdr(487, 268), {idat, iend})) == FormatResult::Dimensions, "a width that is not the object's is refused");
    check(walk(Png(Ihdr(486, 269), {idat, iend})) == FormatResult::Dimensions, "a height that is not the object's is refused");
    check(walk(Png(Ihdr(486, 268), {Chunk("tEXt", Bytes(4, 0x41)), idat, iend})) == FormatResult::AllowList,
          "an ancillary chunk is outside the layout");
    check(walk(Png(Ihdr(486, 268), {Ihdr(486, 268), idat, iend})) == FormatResult::AllowList, "a second IHDR is outside the layout");
    check(walk(Png(Ihdr(486, 268), {iend})) == FormatResult::Grammar, "a picture with no IDAT is refused");
    Bytes cut(good.begin(), good.end() - 3);
    check(walk(cut) == FormatResult::Grammar, "a picture cut short is refused");
    Bytes huge = good;
    huge[8 + 25] = 0xFF;  // the IDAT's length: the top byte, so it reads past the end of the bytes
    check(walk(huge) == FormatResult::Grammar, "a length past the bytes that remain is refused before any add");
    ObjectFacts tight = facts;
    tight.boundBytes = 50;
    check(formats::WalkPng(good.data(), good.size(), tight) == FormatResult::AllowList, "IDAT past the object's bound is refused");
    const Bytes junk(64, 0x41);
    check(walk(junk) == FormatResult::Grammar, "bytes that are not a PNG are refused");
    check(formats::WalkPng(nullptr, 0, facts) == FormatResult::Grammar, "no bytes are refused");
}

void TestRevisions(Checker& check) {
    check(detail::Newer(1, 0) && !detail::Newer(0, 1) && !detail::Newer(5, 5), "a revision is newer by serial arithmetic");
    check(detail::Newer(0, 0xFFFFFFFFu) && !detail::Newer(0xFFFFFFFFu, 0), "a wrap of the counter is still newer");

    const BoardKey b{7, 42};
    check(S::Revision(b) == 0, "a board nobody changed has revision 0");
    check(S::Bump(b) == 1 && S::Bump(b) == 2 && S::Revision(b) == 2, "each applied picture numbers the board one higher");

    // A joiner whose save was cut at revision 2 is owed what moves after it.
    S::SnapshotFor(3);
    std::vector<S::Owed> owed;
    S::OwedTo(3, owed);
    check(owed.empty(), "a joiner whose save holds the board's revision is owed nothing");
    S::Bump(b);
    S::OwedTo(3, owed);
    check(owed.size() == 1 && owed[0].board == b && owed[0].rev == 3, "a revision after the cut is owed, by its number");
    // The stale fallback: the host's last disk save held revision 3.
    S::RecordDiskSnapshot();
    S::Bump(b);
    S::SnapshotFromDisk(4);
    owed.clear();
    S::OwedTo(4, owed);
    check(owed.size() == 1 && owed[0].rev == 4, "a stale join is owed what the last disk save does not hold");
    S::ForgetSnapshot(3);
    S::ForgetSnapshot(4);
    S::Clear();

    // A client: the host's revision announced, the gate, and every way it opens.
    constexpr uint64_t t0 = 10'000;
    check(!S::GateBlocked(b, t0, 1), "a board the host announced nothing for has no gate");
    S::NoteAnnounced(b, 5, 2, 1, t0);
    check(S::GateBlocked(b, t0 + 1, 1), "a newer revision announced than applied keeps a pen-down off the board");
    S::NoteApplied(b, 5);
    check(!S::GateBlocked(b, t0 + 2, 1), "the applied copy opens the gate");
    S::NoteAnnounced(b, 6, 2, 1, t0 + 3);
    S::Settle(b);
    check(!S::GateBlocked(b, t0 + 4, 1), "a copy that ended any other way opens the gate to what was announced");
    S::NoteAnnounced(b, 7, 1, 1, t0 + 5);
    check(!S::GateBlocked(b, t0 + 6, 1), "the author of a revision is never blocked by it");
    S::NoteAnnounced(b, 8, 2, 1, t0 + 7);
    check(S::GateBlocked(b, t0 + 8, 1), "the next announce closes it again");
    check(!S::GateBlocked(b, t0 + 7 + 60'000, 1), "a copy whose fate never arrived is waited for only to the liveness bound");
    S::Clear();
}

bool RunSelftestBody() {
    Checker check;
    TestPngWalk(check);
    TestRevisions(check);
    if (check.pass == check.total) {
        UE_LOGI("object_content selftest: ALL PASS (%d checks)", check.total);
        return true;
    }
    UE_LOGE("object_content selftest FAIL: %d of %d checks passed", check.pass, check.total);
    return false;
}

}  // namespace

bool RunSelftest() {
    static std::once_flag ran;
    static bool verdict = false;
    std::call_once(ran, [] { verdict = RunSelftestBody(); });
    return verdict;
}

}  // namespace coop::object_content
