// coop/object_content/content_selftest.cpp -- the un-gated selftest of the object-content lane's pure parts, run once per
// process (shape: coop/net/bulk/bulk_selftest.cpp): the PNG structure walk on pinned bytes, the revision tables the
// host numbers and a client gates on, the client's held list (a copy waits for the host's announce), what a stream is admitted
// against, the counts a client earns and the whiteboard's reach. The parts that need a session, an object or a link are the
// drill's.

#include "coop/object_content/content_detail.h"

#include "coop/net/bulk/picture_encode.h"
#include "coop/net/crc32.h"
#include "coop/net/net_clock.h"
#include "coop/object_content/content_dev.h"
#include "coop/object_content/formats/png.h"
#include "coop/object_content/formats/png_decode.h"
#include "coop/object_content/kinds/paper_drawable.h"
#include "coop/object_content/kinds/whiteboard.h"
#include "coop/object_content/kinds/window_grime.h"
#include "ue_wrap/core/log.h"

#include "miniz.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>

namespace coop::object_content {
namespace {

using Bytes = std::vector<uint8_t>;
using detail::BoardKey;
namespace S = detail::state;
namespace J = detail::join;

struct Checker {
    int pass = 0;
    int total = 0;
    void operator()(bool ok, const char* what) {
        ++total;
        if (ok) {
            ++pass;
            return;
        }
        ue_wrap::log::WriteUncaptured(ue_wrap::log::Level::Error, "object_content selftest FAIL: %s", what);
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

// The IHDR's 13 data bytes, with the compression and filter methods the PNG specification fixes at 0 as arguments.
Bytes IhdrData(uint32_t w, uint32_t h, uint8_t depth = 8, uint8_t colour = 6, uint8_t interlace = 0, uint8_t compression = 0,
               uint8_t filter = 0) {
    Bytes d;
    Be32(d, w);
    Be32(d, h);
    d.push_back(depth);
    d.push_back(colour);
    d.push_back(compression);
    d.push_back(filter);
    d.push_back(interlace);
    return d;
}

Bytes Ihdr(uint32_t w, uint32_t h, uint8_t depth = 8, uint8_t colour = 6, uint8_t interlace = 0, uint8_t compression = 0,
           uint8_t filter = 0) {
    return Chunk("IHDR", IhdrData(w, h, depth, colour, interlace, compression, filter));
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
    // An object this peer has not published: no size to hold the picture to, the layout still held.
    ObjectFacts unknown;
    unknown.boundBytes = kCeilingBytes;
    check(formats::WalkPng(good.data(), good.size(), unknown) == FormatResult::Ok, "a picture of an object of no known size passes on its structure");
    const Bytes other = Png(Ihdr(100, 50), {idat, iend});
    check(formats::WalkPng(other.data(), other.size(), unknown) == FormatResult::Ok, "and whatever its own size is");
    const Bytes deep = Png(Ihdr(486, 268, 16), {idat, iend});
    check(formats::WalkPng(deep.data(), deep.size(), unknown) == FormatResult::AllowList, "an object of no known size still holds it to the layout");
}

// ---- the bounded decode (formats/png_decode) ----

Bytes Zlib(const Bytes& raw) {
    mz_ulong n = mz_compressBound(static_cast<mz_ulong>(raw.size()));
    Bytes out(n);
    if (mz_compress2(out.data(), &n, raw.data(), static_cast<mz_ulong>(raw.size()), 6) != MZ_OK) return {};
    out.resize(n);
    return out;
}

// `raw` as one zlib stream flushed after every `row` bytes; empty if the compressor fails.
Bytes ZlibByRows(const Bytes& raw, size_t row) {
    mz_stream z{};
    if (mz_deflateInit(&z, 6) != MZ_OK) return {};
    Bytes out(raw.size() * 2 + raw.size() / row * 32);  // a flush costs its block's header and an empty block
    z.next_out = out.data();
    z.avail_out = static_cast<unsigned>(out.size());
    int status = MZ_OK;
    for (size_t at = 0; at < raw.size() && status == MZ_OK; at += row) {
        z.next_in = raw.data() + at;
        z.avail_in = static_cast<unsigned>(std::min(row, raw.size() - at));
        status = mz_deflate(&z, at + row < raw.size() ? MZ_SYNC_FLUSH : MZ_FINISH);
    }
    out.resize(status == MZ_STREAM_END ? z.total_out : 0);
    mz_deflateEnd(&z);
    return out;
}

// A PNG of `w` x `h` whose one IDAT is `stream`.
Bytes PngOfStream(uint32_t w, uint32_t h, const Bytes& stream) {
    return Png(Ihdr(w, h), {Chunk("IDAT", stream), Chunk("IEND", {})});
}

// `rgba` (w x h) as scanlines, each filtered by its own entry of `types`, by the PNG specification's forward filters.
Bytes FilterRows(const Bytes& rgba, uint32_t w, uint32_t h, const std::vector<uint8_t>& types) {
    const size_t stride = static_cast<size_t>(w) * 4;
    Bytes out;
    for (uint32_t y = 0; y < h; ++y) {
        out.push_back(types[y]);
        for (size_t i = 0; i < stride; ++i) {
            const int cur = rgba[y * stride + i];
            const int a = i >= 4 ? rgba[y * stride + i - 4] : 0;
            const int b = y ? rgba[(y - 1) * stride + i] : 0;
            const int c = (y && i >= 4) ? rgba[(y - 1) * stride + i - 4] : 0;
            int pred = 0;
            switch (types[y]) {
            case 1: pred = a; break;
            case 2: pred = b; break;
            case 3: pred = (a + b) / 2; break;
            case 4: {
                const int p = a + b - c, pa = std::abs(p - a), pb = std::abs(p - b), pc = std::abs(p - c);
                pred = (pa <= pb && pa <= pc) ? a : (pb <= pc ? b : c);
                break;
            }
            default: break;
            }
            out.push_back(static_cast<uint8_t>(cur - pred));
        }
    }
    return out;
}

void TestPngDecode(Checker& check) {
    namespace D = formats::png_decode;
    using R = D::Refusal;
    auto decode = [](const Bytes& b) {
        D::Image img;
        return D::Decode(b.data(), b.size(), img);
    };

    // Every scanline filter, undone: each row of this picture is filtered differently.
    Bytes pic(5 * 5 * 4);
    uint32_t s = 99;
    for (uint8_t& b : pic) {
        s = s * 1664525u + 1013904223u;
        b = static_cast<uint8_t>(s >> 24);
    }
    D::Image got;
    const Bytes filtered = PngOfStream(5, 5, Zlib(FilterRows(pic, 5, 5, {0, 1, 2, 3, 4})));
    check(D::Decode(filtered.data(), filtered.size(), got) == R::None && got.width == 5 && got.height == 5 && got.rgba == pic,
          "a picture of all five scanline filters decodes to its own pixels");

    const Bytes rows = FilterRows(pic, 5, 5, {0, 0, 0, 0, 0});
    check(decode(PngOfStream(5, 5, Zlib(rows))) == R::None, "the plain picture decodes");
    Bytes badFilter = rows;
    badFilter[2 * (1 + 20)] = 5;
    check(decode(PngOfStream(5, 5, Zlib(badFilter))) == R::Filter, "a filter byte over 4 is refused");

    check(decode(Png(Ihdr(0, 5), {Chunk("IDAT", Zlib(rows)), Chunk("IEND", {})})) == R::Size, "an IHDR of width 0 is refused");
    check(decode(Png(Ihdr(5, 0), {Chunk("IDAT", Zlib(rows)), Chunk("IEND", {})})) == R::Size, "an IHDR of height 0 is refused");
    check(decode(Png(Ihdr(1025, 5), {Chunk("IDAT", Zlib(rows)), Chunk("IEND", {})})) == R::Size, "an IHDR of width over 1024 is refused");
    check(decode(Png(Ihdr(5, 1025), {Chunk("IDAT", Zlib(rows)), Chunk("IEND", {})})) == R::Size, "an IHDR of height over 1024 is refused");
    check(decode(Png(Ihdr(5, 5, 16), {Chunk("IDAT", Zlib(rows)), Chunk("IEND", {})})) == R::Header, "another bit depth is refused");
    check(decode(Png(Ihdr(5, 5, 8, 2), {Chunk("IDAT", Zlib(rows)), Chunk("IEND", {})})) == R::Header, "another colour type is refused");
    check(decode(Png(Ihdr(5, 5, 8, 6, 1), {Chunk("IDAT", Zlib(rows)), Chunk("IEND", {})})) == R::Header, "an interlaced picture is refused");
    check(decode(Png(Ihdr(5, 5, 8, 6, 0, 1), {Chunk("IDAT", Zlib(rows)), Chunk("IEND", {})})) == R::Header,
          "a compression method other than 0 is refused");
    check(decode(Png(Ihdr(5, 5, 8, 6, 0, 0, 1), {Chunk("IDAT", Zlib(rows)), Chunk("IEND", {})})) == R::Header,
          "a filter method other than 0 is refused");
    Bytes shortHeader = IhdrData(5, 5), longHeader = IhdrData(5, 5);
    shortHeader.pop_back();
    longHeader.push_back(0);
    check(decode(Png(Chunk("IHDR", shortHeader), {Chunk("IDAT", Zlib(rows)), Chunk("IEND", {})})) == R::Grammar,
          "an IHDR of 12 bytes is refused");
    check(decode(Png(Chunk("IHDR", longHeader), {Chunk("IDAT", Zlib(rows)), Chunk("IEND", {})})) == R::Grammar,
          "an IHDR of 14 bytes is refused");

    // The output bound is the header's: 5 rows of 21 bytes is 105. A stream of 8 MiB of zeros is a bomb, and one byte over is long.
    check(decode(PngOfStream(1024, 1024, Zlib(Bytes(8u << 20, 0)))) == R::Bomb, "a stream that inflates far past the header's size is refused");
    check(decode(PngOfStream(5, 5, Zlib(Bytes(5 * 21 + 1, 0)))) == R::Bomb, "a stream one byte past the header's size is refused");
    check(decode(PngOfStream(5, 5, Zlib(Bytes(5 * 21 - 1, 0)))) == R::Short, "a stream one byte short of the header's size is refused");
    check(decode(PngOfStream(5, 5, Zlib(Bytes()))) == R::Short, "a stream of nothing is refused");

    Bytes stream = Zlib(rows);
    Bytes wrongAdler = stream;
    wrongAdler.back() ^= 0x01;
    check(decode(PngOfStream(5, 5, wrongAdler)) == R::Adler, "a wrong Adler-32 is refused");
    Bytes wrongHeader = stream;
    wrongHeader[0] ^= 0xFF;
    check(decode(PngOfStream(5, 5, wrongHeader)) == R::Zlib, "a wrong zlib header is refused");
    Bytes trailing = stream;
    trailing.push_back(0);
    check(decode(PngOfStream(5, 5, trailing)) == R::Trailing, "a byte after the zlib stream is refused");
    // A stream that stops where more is owed is the inflater's own failure (it is never told more input will come).
    check(decode(PngOfStream(5, 5, Bytes(stream.begin(), stream.begin() + static_cast<std::ptrdiff_t>(stream.size() / 2)))) == R::Zlib,
          "a stream cut in the middle is refused");
    check(decode(PngOfStream(5, 5, Bytes(stream.begin(), stream.end() - 4))) == R::Zlib, "a stream cut before its Adler-32 is refused");
    check(decode(PngOfStream(5, 5, Bytes(1, stream[0]))) == R::Zlib, "a stream of one byte is refused before any output exists");
    Bytes preset = stream;
    preset[1] |= 0x20;
    check(decode(PngOfStream(5, 5, preset)) == R::Zlib, "a zlib header that names a preset dictionary is refused");

    // The image data may arrive in several IDAT chunks, an empty one among them: one zlib stream across all of them.
    const std::ptrdiff_t half = static_cast<std::ptrdiff_t>(stream.size() / 2);
    const Bytes firstHalf(stream.begin(), stream.begin() + half), secondHalf(stream.begin() + half, stream.end());
    const Bytes severalIdat = Png(Ihdr(5, 5), {Chunk("IDAT", firstHalf), Chunk("IDAT", {}), Chunk("IDAT", secondHalf), Chunk("IEND", {})});
    check(D::Decode(severalIdat.data(), severalIdat.size(), got) == R::None && got.rgba == pic,
          "a stream across several IDAT chunks, an empty one among them, decodes to the picture");

    const Bytes good = PngOfStream(5, 5, stream);
    Bytes afterEnd = good;
    afterEnd.push_back(0);
    check(decode(afterEnd) == R::Grammar, "a byte after IEND is refused");
    check(decode(Bytes(good.begin(), good.end() - 3)) == R::Grammar, "a picture cut short is refused");
    check(decode(Png(Ihdr(5, 5), {Chunk("IEND", {})})) == R::Grammar, "a picture with no image data is refused");
    check(decode(Png(Ihdr(5, 5), {Chunk("tEXt", Bytes(4, 0x41)), Chunk("IDAT", stream), Chunk("IEND", {})})) == R::Grammar,
          "a chunk other than IDAT is refused");
    check(decode(Bytes(64, 0x41)) == R::Signature, "bytes that are not a PNG are refused");
    check(D::Decode(nullptr, 0, got) == R::Signature && got.rgba.empty(), "no bytes are refused and leave nothing");

    // Blocks that write nothing, put after the zlib header where the stream stands on a byte: the stream still ends right.
    Bytes empties(stream.begin(), stream.begin() + 2);
    for (int i = 0; i < 8192; ++i) empties.insert(empties.end(), {0x00, 0x00, 0x00, 0xFF, 0xFF});
    empties.insert(empties.end(), stream.begin() + 2, stream.end());
    check(decode(PngOfStream(5, 5, empties)) == R::Zlib, "a stream of many empty blocks is refused");
    // The honest stream with the most blocks for its bytes: one pixel wide, the compressor flushed after every row.
    constexpr uint32_t kWide = 1, kTall = 1024;
    Bytes tall(kWide * kTall * 4, 0xFF);
    for (size_t i = 0; i < tall.size(); i += 4) tall[i] = static_cast<uint8_t>(i / 4 * 7);
    const Bytes tallRows = FilterRows(tall, kWide, kTall, std::vector<uint8_t>(kTall, 0));
    const Bytes byRows = PngOfStream(kWide, kTall, ZlibByRows(tallRows, 1 + kWide * 4));
    check(D::Decode(byRows.data(), byRows.size(), got) == R::None && got.rgba == tall,
          "a picture whose stream is flushed after every row opens");
    // More blocks than a stream may begin before it has written anything: each has written what pays for it.
    const Bytes wide(64 * 1024 * 4, 0xFF);
    const Bytes wideRows = FilterRows(wide, 64, 1024, std::vector<uint8_t>(1024, 0));
    const Bytes byPieces = PngOfStream(64, 1024, ZlibByRows(wideRows, 120));
    check(D::Decode(byPieces.data(), byPieces.size(), got) == R::None && got.rgba == wide,
          "a picture whose stream is flushed after every 120 bytes opens");
}

// The host's encode and the client's decode meet: what the worker makes passes the walk and decodes to the pixels it was given.
void TestEncodeMeetsDecode(Checker& check) {
    constexpr int32_t kW = 40, kH = 30;
    coop::net::bulk::EncodeJob job;
    job.width = kW;
    job.height = kH;
    job.pixels.resize(static_cast<size_t>(kW) * kH * 4);
    uint32_t s = 4242;
    for (uint8_t& b : job.pixels) {
        s = s * 1664525u + 1013904223u;
        b = static_cast<uint8_t>(s >> 24);
    }
    const coop::net::bulk::EncodeResult made = coop::net::bulk::ProcessEncode(job);
    check(made.Ok() && made.png, "a 40 x 30 picture is encoded");
    if (!made.Ok() || !made.png) return;
    ObjectFacts facts;
    facts.width = static_cast<uint32_t>(kW);
    facts.height = static_cast<uint32_t>(kH);
    facts.boundBytes = static_cast<uint32_t>(coop::net::bulk::kEncodeMaxBytes);
    check(formats::WalkPng(made.png->data(), made.png->size(), facts) == FormatResult::Ok, "the encoded PNG passes the strict walk");
    formats::png_decode::Image img;
    check(formats::png_decode::Decode(made.png->data(), made.png->size(), img) == formats::png_decode::Refusal::None &&
              img.width == kW && img.height == kH,
          "the encoded PNG decodes at its own size");
    bool same = img.rgba.size() == job.pixels.size();
    for (size_t i = 0; same && i + 4 <= img.rgba.size(); i += 4)
        same = img.rgba[i] == job.pixels[i + 2] && img.rgba[i + 1] == job.pixels[i + 1] && img.rgba[i + 2] == job.pixels[i] &&
               img.rgba[i + 3] == job.pixels[i + 3];
    check(same, "the decode gives back the readback's pixels, the blue and red swapped to RGBA");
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
    {
        // The gate says it opened by the bound, on purpose: the line is held, not logged, and asserted as said.
        ue_wrap::log::Capture held;
        check(!S::GateBlocked(b, t0 + 7 + 60'000, 1), "a copy whose fate never arrived is waited for only to the liveness bound");
        check(held.Count(ue_wrap::log::Level::Warn) == 1 && held.Holds("opened by its liveness bound"),
              "the gate opened by the liveness bound says so");
    }
    S::Clear();
}

// A host's copy of `rev` of `b`, as a client holds it; no adapter is registered for kind 7, so a copy that passes the
// announce check ends at "no object", which is how the test sees it was released.
detail::Copy HostCopy(BoardKey b, uint32_t rev, const detail::B::BytesPtr& bytes) {
    detail::Copy c;
    c.board = b;
    c.rev = rev;
    c.bytes = bytes;
    return c;
}

bool WaitsFor(BoardKey b, J::Why why) {
    J::Why w = J::Why::NoObject;
    return J::HeldWhy(b, w) && w == why;
}

void TestAnnounceHold(Checker& check) {
    constexpr Kind kKind = 7;
    constexpr uint8_t kAuthor = 2, kMe = 1;
    S::Clear();
    J::ClearHeld();
    const uint64_t t0 = coop::net::NowMs();
    const detail::B::BytesPtr small = std::make_shared<const detail::B::Bytes>(16, uint8_t{0});

    // A copy is held until its revision is announced here.
    const BoardKey a{kKind, 100};
    const detail::Copy ca = HostCopy(a, 3, small);
    check(detail::sink::ApplyCopy(ca) == detail::sink::Applied::WaitAnnounce, "a host's copy of a revision never announced waits");
    detail::Copy theirs = ca;
    theirs.src = 2;
    check(detail::sink::ApplyCopy(theirs) != detail::sink::Applied::WaitAnnounce, "a client's picture on the host is not ordered by an announce");
    J::Hold(ca, J::Why::WaitAnnounce);
    J::TickHeld(t0);
    check(J::HeldCount() == 1 && WaitsFor(a, J::Why::WaitAnnounce), "a held copy stays held while nothing is announced");
    S::NoteAnnounced(a, 2, kAuthor, kMe, t0);
    J::NoteAnnounce(a);
    J::TickHeld(t0 + 1);
    check(WaitsFor(a, J::Why::WaitAnnounce), "an announce of an older revision does not release it");
    S::NoteAnnounced(a, 3, kAuthor, kMe, t0 + 2);
    J::NoteAnnounce(a);
    J::TickHeld(t0 + 3);
    check(WaitsFor(a, J::Why::NoObject), "the announce of its revision releases it to the next wait");
    J::ClearHeld();

    // A newer announce drops it and leaves the gate shut.
    const BoardKey b{kKind, 101};
    J::Hold(HostCopy(b, 3, small), J::Why::WaitAnnounce);
    S::NoteAnnounced(b, 4, kAuthor, kMe, t0 + 4);
    J::NoteAnnounce(b);
    J::TickHeld(t0 + 5);
    check(J::HeldCount() == 0, "an announce of a newer revision drops the held copy");
    check(S::GateBlocked(b, t0 + 6, 1), "a copy dropped for a newer announce does not open the pen-down gate");

    // The bound: dropped, never applied.
    const BoardKey c{kKind, 102};
    J::Hold(HostCopy(c, 5, small), J::Why::WaitAnnounce);
    J::TickHeld(t0 + J::kAnnounceWaitMs - 1);
    check(WaitsFor(c, J::Why::WaitAnnounce), "a copy waits for its announce up to the bound");
    {
        // The drop at the bound says so, on purpose: the line is held, not logged, and asserted as said.
        ue_wrap::log::Capture held;
        J::TickHeld(coop::net::NowMs() + J::kAnnounceWaitMs + 1);
        check(J::HeldCount() == 0 && !S::Heard(c, 5), "a copy whose announce never came is dropped at the bound");
        check(held.Count(ue_wrap::log::Level::Warn) == 1 && held.Holds("did not announce revision 5"),
              "a copy dropped at the bound says the announce never came");
    }

    // A board's death drops its copy and what was heard of it.
    const BoardKey d{kKind, 103};
    S::NoteAnnounced(d, 1, kAuthor, kMe, t0 + 7);
    J::Hold(HostCopy(d, 1, small), J::Why::CanvasOpen);
    OnObjectGone(kKind, 103);
    check(J::HeldCount() == 0 && !S::Heard(d, 0), "the death of a board drops its held copy and its row");

    // The caps: copies and bytes. The list says every copy it pushes out, on purpose: those lines are held, not logged, and
    // each cap asserts that its line WAS said (the first drop at once, the rest summed when the held list is cleared).
    S::Clear();
    J::ClearHeld();
    {
        ue_wrap::log::Capture held;
        const int failedBefore = check.total - check.pass;
        for (uint32_t i = 0; i < J::kHeldMax + 6; ++i) J::Hold(HostCopy(BoardKey{kKind, 200 + i}, 1, small), J::Why::WaitAnnounce);
        check(J::HeldCount() == J::kHeldMax && !WaitsFor(BoardKey{kKind, 200}, J::Why::WaitAnnounce) &&
                  WaitsFor(BoardKey{kKind, 200 + J::kHeldMax + 5}, J::Why::WaitAnnounce),
              "the held copies are at most kHeldMax, the oldest dropped");
        check(held.Count(ue_wrap::log::Level::Warn) == 1 &&
                  held.Holds("object_content: dropped the oldest held copy: the held list is at its cap") && !held.Holds("slot"),
              "the first copy past kHeldMax is said at once, with no slot");
        J::ClearHeld();
        check(held.Count(ue_wrap::log::Level::Warn) == 2 &&
                  held.Holds("5 more before the session ended (no sender x5) -- the last: dropped the oldest held copy"),
              "the five after it are summed into one line when the list is cleared");
        held.Clear();
        const detail::B::BytesPtr big = std::make_shared<const detail::B::Bytes>(3u * 1024u * 1024u, uint8_t{0});
        for (uint32_t i = 0; i < 7; ++i) J::Hold(HostCopy(BoardKey{kKind, 300 + i}, 1, big), J::Why::WaitAnnounce);
        check(J::HeldBytes() <= J::kHeldMaxBytes && J::HeldCount() == 5 && !WaitsFor(BoardKey{kKind, 300}, J::Why::WaitAnnounce),
              "the held copies are at most kHeldMaxBytes, the oldest dropped");
        check(held.Count(ue_wrap::log::Level::Warn) == 1 &&
                  held.Holds("object_content: dropped the oldest held copy: the held list is at its cap"),
              "the byte cap says its first drop at once, as a line of its own");
        J::ClearHeld();
        check(held.Count(ue_wrap::log::Level::Warn) == 2 && held.Holds("1 more before the session ended (no sender x1)"),
              "the one after it is summed into one line when the list is cleared");
        if (check.total - check.pass != failedBefore) held.PrintHeld("object_content selftest: the held caps");
    }
    J::ClearHeld();
    for (uint32_t i = 0; i < S::kAnnounceRowsMax + 44; ++i) S::NoteAnnounced(BoardKey{kKind, 1000 + i}, 1, kAuthor, kMe, t0 + i);
    check(S::RowCount() == S::kAnnounceRowsMax && !S::Heard(BoardKey{kKind, 1000}, 0) &&
              S::Heard(BoardKey{kKind, 1000 + S::kAnnounceRowsMax + 43}, 0),
          "the rows an announce alone makes are at most kAnnounceRowsMax, the oldest dropped");
    S::Clear();
}

bool NoFacts(Key, ObjectFacts&) { return false; }
bool BoardFacts(Key, ObjectFacts& out) {
    out.width = 486;
    out.height = 268;
    out.boundBytes = 522284;
    return true;
}
bool KeyString(Key, wchar_t*, size_t) { return false; }

void TestAdmitFacts(Checker& check) {
    Adapter none, has;
    none.facts = &NoFacts;
    has.facts = &BoardFacts;
    ObjectFacts f;
    check(!detail::sink::AdmitFacts(true, none, 1, f), "the host refuses a stream for an object it has none of");
    check(detail::sink::AdmitFacts(false, none, 1, f) && f.width == 0 && f.height == 0 && f.boundBytes == kCeilingBytes,
          "a client admits the host's picture of an object it has not published, under the ceiling and with no size");
    check(detail::sink::AdmitFacts(true, has, 1, f) && f.width == 486 && f.height == 268 && f.boundBytes == 522284,
          "a host admits an object it holds under that object's own facts");
    check(detail::sink::AdmitFacts(false, has, 1, f) && f.width == 486 && f.boundBytes == 522284,
          "a client admits an object it has published under that object's own facts");
    Adapter keyed, keyless;
    keyed.claimKeyOf = &KeyString;
    check(Announces(keyed) && !Announces(keyless), "only a kind with a claim key has an announce to wait for");
}

void TestStrikeCounts(Checker& check) {
    namespace K = detail::sink;
    K::ForgetStrikeCounts();
    K::StrikeCountsKeyed("guid-a", 1).strikes = 2;
    K::StrikeCountsKeyed("guid-a", 1).decodeFails = 3;
    check(K::StrikeCountsKeyed("guid-a", 5).strikes == 2 && K::StrikeCountsKeyed("guid-a", 5).decodeFails == 3,
          "a person's counts follow it to another slot: a reconnect does not start them again");
    check(K::StrikeCountsKeyed("guid-b", 1).strikes == 0, "another person starts clean");
    K::StrikeCountsKeyed("", 7).strikes = 1;
    check(K::StrikeCountsKeyed("", 7).strikes == 1 && K::StrikeCountsKeyed("", 8).strikes == 0,
          "a peer with no proved guid is counted by its slot's life");
    for (int i = 0; i < 300; ++i) K::StrikeCountsKeyed("filler-" + std::to_string(i), 1);
    check(&K::StrikeCountsKeyed("one-too-many", 9) == &K::StrikeCountsKeyed("", 9),
          "past the table's cap a new person is counted by its slot's life");
    K::StrikeCountsKeyed("", 7) = detail::sink::StrikeCounts{};   // the slot's life counts are not the test's to leave behind
    K::StrikeCountsKeyed("", 9) = detail::sink::StrikeCounts{};
    K::ForgetStrikeCounts();
    check(K::StrikeCountsKeyed("guid-a", 1).strikes == 0, "the session's end forgets every person's counts");
    K::ForgetStrikeCounts();
}

// A paper's facts are a constant, so a hostile picture is held to 210 x 128 whatever key it names (the walk is the kind's format).
void TestPaperFacts(Checker& check) {
    const ObjectFacts facts = paper_drawable::ConstantFacts();
    const Bytes idat = Chunk("IDAT", Bytes(100, 0x5A));
    const Bytes iend = Chunk("IEND", {});
    auto walk = [&](uint32_t w, uint32_t h) {
        const Bytes b = Png(Ihdr(w, h), {idat, iend});
        return formats::WalkPng(b.data(), b.size(), facts);
    };
    check(walk(210, 128) == FormatResult::Ok, "a 210 x 128 picture passes under the paper's facts");
    check(walk(8192, 8192) == FormatResult::Dimensions, "an 8192 x 8192 header is refused under the paper's facts");
    check(walk(210, 129) == FormatResult::Dimensions && walk(211, 128) == FormatResult::Dimensions,
          "a paper picture of any other size is refused");
    check(facts.boundBytes < kCeilingBytes, "a paper's bound is far under the lane's ceiling");
}

bool RunSelftestBody() {
    dev::NoRedsScope noReds;   // the checks are of the product's rules: a drill's red on this peer is not read here
    Checker check;
    TestPngWalk(check);
    TestPngDecode(check);
    TestEncodeMeetsDecode(check);
    TestRevisions(check);
    TestAnnounceHold(check);
    TestAdmitFacts(check);
    TestStrikeCounts(check);
    whiteboard::SelfTest([&check](bool ok, const char* what) { check(ok, what); });
    paper_drawable::SelfTest([&check](bool ok, const char* what) { check(ok, what); });
    window_grime::SelfTest([&check](bool ok, const char* what) { check(ok, what); });
    TestPaperFacts(check);
    coop::content_budget::SelfTest([&check](bool ok, const char* what) { check(ok, what); });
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
