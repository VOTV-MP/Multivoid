// coop/printer_model/model_selftest_file.cpp -- the selftest's picture and model file rows (model_selftest_detail.h). The
// PNGs and the broken files are forged here from pinned values.

#include "model_selftest_detail.h"

#include "coop/net/crc32.h"
#include "coop/object_content/content_adapter.h"
#include "coop/object_content/formats/png.h"
#include "coop/printer_model/model_file.h"
#include "coop/printer_model/model_png.h"

#include "miniz.h"

#include <algorithm>
#include <cstddef>
#include <initializer_list>
#include <string>
#include <utility>
#include <vector>

namespace coop::printer_model::selftest {
namespace {

using Data = std::vector<uint8_t>;

// ---- forged PNGs ------------------------------------------------------------------------------------------------------

void PutBe32(Data& out, uint32_t v) {
    for (int shift = 24; shift >= 0; shift -= 8) out.push_back(static_cast<uint8_t>(v >> shift));
}

void Chunk(Data& png, const char (&type)[5], const Data& data) {
    PutBe32(png, static_cast<uint32_t>(data.size()));
    const size_t at = png.size();
    png.insert(png.end(), type, type + 4);
    png.insert(png.end(), data.begin(), data.end());
    PutBe32(png, coop::net::Crc32(png.data() + at, 4 + data.size()));
}

// The zlib stream of `raw` at the fastest level.
Data Deflate(const Data& raw) {
    mz_ulong n = mz_compressBound(static_cast<mz_ulong>(raw.size()));
    Data out(n);
    if (mz_compress2(out.data(), &n, raw.data(), static_cast<mz_ulong>(raw.size()), MZ_BEST_SPEED) != MZ_OK) return {};
    out.resize(n);
    return out;
}

struct Layout {
    uint32_t width, height;
    uint8_t depth, colour, interlace;
};

// The zlib stream of `raw` as stored blocks of `piece` bytes.
Data Stored(const Data& raw, size_t piece) {
    Data out = {0x78, 0x01};
    for (size_t at = 0; at < raw.size(); at += piece) {
        const size_t n = std::min(piece, raw.size() - at);
        const uint16_t len = static_cast<uint16_t>(n), inverse = static_cast<uint16_t>(~len);
        out.insert(out.end(), {static_cast<uint8_t>(at + n == raw.size()), static_cast<uint8_t>(len), static_cast<uint8_t>(len >> 8),
                               static_cast<uint8_t>(inverse), static_cast<uint8_t>(inverse >> 8)});
        out.insert(out.end(), raw.begin() + static_cast<std::ptrdiff_t>(at), raw.begin() + static_cast<std::ptrdiff_t>(at + n));
    }
    PutBe32(out, static_cast<uint32_t>(mz_adler32(MZ_ADLER32_INIT, raw.data(), raw.size())));
    return out;
}

// A PNG whose IDAT is `stream`, with `between` as chunks already made standing after the IHDR.
Data PngOfStream(const Layout& l, const Data& stream, const Data& between = {}) {
    Data png = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A}, ihdr;
    PutBe32(ihdr, l.width);
    PutBe32(ihdr, l.height);
    ihdr.insert(ihdr.end(), {l.depth, l.colour, 0, 0, l.interlace});
    Chunk(png, "IHDR", ihdr);
    png.insert(png.end(), between.begin(), between.end());
    Chunk(png, "IDAT", stream);
    Chunk(png, "IEND", {});
    return png;
}

// The same of the filtered scanlines `raw`.
Data Png(const Layout& l, const Data& raw, const Data& between = {}) { return PngOfStream(l, Deflate(raw), between); }

// A pinned-layout picture of `width` x `height` zeros.
Data Zeros(uint32_t width, uint32_t height) {
    return Png({width, height, 8, 6, 0}, Data(static_cast<size_t>(height) * (1 + width * 4u), 0));
}

// ---- the picture reader -----------------------------------------------------------------------------------------------

Refusal Decode(const Data& png, Picture& out) { return DecodePicture(png.data(), png.size(), out); }

// `png` reads as `width` pixels in a row of the given RGBA values.
bool Reads(const Data& png, uint32_t width, std::initializer_list<uint8_t> rgba) {
    Picture p;
    return Decode(png, p) == Refusal::None && p.width == width && p.rgba == Data(rgba);
}

// The 5 x 5 RGB picture whose pixel (x, y) is (x, y, x + y), plain or in Adam7's passes.
Data Five(bool adam7) {
    static constexpr int kPasses[7][4] = {{0, 0, 8, 8}, {4, 0, 8, 8}, {0, 4, 4, 8}, {2, 0, 4, 4},
                                          {0, 2, 2, 4}, {1, 0, 2, 2}, {0, 1, 1, 2}};
    static constexpr int kPlain[1][4] = {{0, 0, 1, 1}};
    const auto* const passes = adam7 ? kPasses : kPlain;
    Data raw;
    for (int i = 0; i < (adam7 ? 7 : 1); ++i) {
        const int* const p = passes[i];
        for (int y = p[1]; y < 5 && p[0] < 5; y += p[3]) {
            raw.push_back(0);
            for (int x = p[0]; x < 5; x += p[2])
                raw.insert(raw.end(), {static_cast<uint8_t>(x), static_cast<uint8_t>(y), static_cast<uint8_t>(x + y)});
        }
    }
    return Png({5, 5, 8, 2, static_cast<uint8_t>(adam7 ? 1 : 0)}, raw);
}

}  // namespace

void PictureRows(Checker& check) {
    check(Reads(Png({8, 1, 1, 0, 0}, {0, 0xA0}), 8,
                {255, 255, 255, 255, 0, 0, 0, 255, 255, 255, 255, 255, 0, 0, 0, 255,
                 0, 0, 0, 255, 0, 0, 0, 255, 0, 0, 0, 255, 0, 0, 0, 255}),
          "grey of 1 bit");
    Data key;
    Chunk(key, "tRNS", {0, 7});
    check(Reads(Png({2, 1, 8, 0, 0}, {0, 7, 9}, key), 2, {7, 7, 7, 0, 9, 9, 9, 255}), "grey with its transparent shade");
    check(Reads(Png({1, 1, 16, 2, 0}, {0, 0x12, 0x34, 0x56, 0x78, 0x9A, 0xBC}), 1, {0x12, 0x56, 0x9A, 255}),
          "RGB of 16 bit keeps the high bytes");
    Data palette;
    Chunk(palette, "PLTE", {1, 2, 3, 4, 5, 6});
    Chunk(palette, "tRNS", {128});
    check(Reads(Png({2, 1, 4, 3, 0}, {0, 0x01}, palette), 2, {1, 2, 3, 128, 4, 5, 6, 255}), "a palette with tRNS");
    Picture p;
    check.Is(Decode(Png({2, 1, 4, 3, 0}, {0, 0x02}, palette), p), Refusal::BadPalette, "an index past the palette");
    check.Is(Decode(Png({2, 1, 4, 3, 0}, {0, 0x00}), p), Refusal::BadPalette, "a palette picture with no palette");
    check(Reads(Png({1, 1, 8, 4, 0}, {0, 40, 50}), 1, {40, 40, 40, 50}), "grey with alpha");
    check(Reads(Png({2, 1, 8, 6, 0}, {1, 1, 2, 3, 4, 5, 5, 5, 5}), 2, {1, 2, 3, 4, 6, 7, 8, 9}), "RGBA, sub-filtered");

    Picture plain, laced;
    check(Decode(Five(false), plain) == Refusal::None && Decode(Five(true), laced) == Refusal::None &&
              laced.rgba == plain.rgba && plain.rgba.size() == 100 && plain.rgba[4 * 7] == 2 && plain.rgba[4 * 7 + 2] == 3,
          "Adam7 reads as the plain picture does");

    Data phys;
    Chunk(phys, "pHYs", {0, 0, 0x0B, 0x13, 0, 0, 0x0B, 0x13, 1});
    const Data rgb = Png({2, 1, 8, 2, 0}, {0, 1, 2, 3, 4, 5, 6}, phys);
    check(Reads(rgb, 2, {1, 2, 3, 255, 4, 5, 6, 255}), "an RGB PNG with pHYs");
    Data pinned;
    coop::object_content::ObjectFacts facts;
    facts.boundBytes = kFileMaxBytes;
    check(Decode(rgb, p) == Refusal::None && EncodePicture(p, pinned) &&
              coop::object_content::formats::WalkPng(pinned.data(), pinned.size(), facts) ==
                  coop::object_content::FormatResult::Ok,
          "written again it has the pinned layout");

    check.Is(Decode({'G', 'I', 'F', '8', '9', 'a', 0, 0}, p), Refusal::NotPng, "not a PNG");
    check.Is(Decode(Png({1, 1, 8, 6, 0}, Data(1u << 20, 0)), p), Refusal::Bomb, "a deflate bomb in a picture");
    check.Is(Decode(Png({1, 2, 8, 6, 0}, {0, 1, 2, 3, 4}), p), Refusal::Short, "a row too few");
    // The stream is read through a window, in several calls: the blocks it may begin grow with what all of them wrote.
    const Data rows(1024 * (1 + 64 * 4), 0);
    check.Is(Decode(PngOfStream({64, 1024, 8, 6, 0}, Stored(rows, 60)), p), Refusal::None, "a picture of 4387 small blocks");
    check.Is(Decode(PngOfStream({64, 1024, 8, 6, 0}, Stored(rows, 30)), p), Refusal::BadStream, "a picture of 8773 tiny blocks");
    check.Is(Decode(Png({1, 1, 8, 6, 0}, {5, 1, 2, 3, 4}), p), Refusal::BadFilter, "a filter of 5");
    check.Is(Decode(Png({8193, 1, 8, 6, 0}, {0}), p), Refusal::ImageSize, "a side of 8193");
    check.Is(Decode(Png({1, 1, 4, 2, 0}, {0}), p), Refusal::BadHeader, "RGB of 4 bits");
    Data crc = rgb;
    crc.back() ^= 1;
    check.Is(Decode(crc, p), Refusal::BadCrc, "a wrong CRC");
    Data critical;
    Chunk(critical, "ABcd", {1});
    check.Is(Decode(Png({1, 1, 8, 0, 0}, {0, 1}, critical), p), Refusal::BadChunk, "an unknown critical chunk");

    Picture wide;
    wide.width = 3000;
    wide.height = 2;
    wide.rgba.assign(3000u * 2 * 4, 90);
    check(HalveToSide(wide, 2048) && wide.width == 1500 && wide.height == 1 && wide.rgba.size() == 6000 && wide.rgba[0] == 90,
          "a side over the step is halved");
    check(HalveToSide(wide, 512) && wide.width == 375 && wide.height == 1, "and halved again, a side of 1 staying");
}

// ---- the model file ---------------------------------------------------------------------------------------------------

namespace {

const char* const kObj = "v 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 3\n";
const char* const kRawObj = "v 0.0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 3\n";  // kObj as its reader does not write it

Entry Text(Role role, const std::string& text) {
    Entry e;
    e.role = role;
    e.rawBytes = static_cast<uint32_t>(text.size());
    PackText(text, e.packed);
    return e;
}

Entry Picture8(const char* name, const Data& png, Role role = Role::Diffuse) {
    return Entry{role, name, static_cast<uint32_t>(png.size()), png};
}

Data File(const std::vector<Entry>& entries) {
    Data out;
    Serialize(entries, out);
    return out;
}

Refusal Read(const Data& file) {
    Model m;
    return ReadModel(file.data(), file.size(), m);
}

}  // namespace

void FileRows(Checker& check) {
    const Data dot = Zeros(2, 2);
    Model model;
    model.obj = "mtllib m.mtl\n" + std::string(kObj);
    model.hasMtl = model.hasCfg = true;
    model.mtl = "newmtl a\n";
    model.cfg = "is_lamp=1\n";
    model.textures = {{Role::Pbr, "box", dot}, {Role::Diffuse, "mAmB", dot}, {Role::Diffuse, "", dot}};
    Data file;
    Model got;
    check(WriteModel(model, file) == Refusal::None, "a model is written");
    check.Is(ReadModel(file.data(), file.size(), got), Refusal::None, "and read");
    check(got.obj == model.obj && got.mtl == model.mtl && got.cfg == model.cfg && got.hasMtl && got.hasCfg &&
              got.textures.size() == 3 && got.textures[0].name.empty() && got.textures[1].name == "mAmB" &&
              got.textures[2].role == Role::Pbr && got.textures[2].png == dot,
          "its parts are the parts written, the textures by role and name");
    model = Model{};
    model.obj = "mtllib m.mtl\n" + std::string(kObj);
    model.hasMtl = true;
    check(WriteModel(model, file) == Refusal::None && Read(file) == Refusal::None, "an mtl of no materials");

    const Entry obj = Text(Role::Obj, kObj), mtl = Text(Role::Mtl, "newmtl a\n"), cfg = Text(Role::Cfg, "is_lamp=1\n");
    const Data good = File({obj});
    check.Is(Read(good), Refusal::None, "an obj alone");
    check.Is(Read(File({obj, cfg, mtl})), Refusal::BadOrder, "an entry out of order");
    check.Is(Read(File({obj, cfg, cfg})), Refusal::BadOrder, "an entry repeated");
    check.Is(Read(File({obj, Picture8("Wall", dot), Picture8("wall", dot)})), Refusal::BadOrder,
             "two textures equal but for case");
    Data trailing = good;
    trailing.push_back(0);
    check.Is(Read(trailing), Refusal::Trailing, "a trailing byte");
    Data cut = good;
    cut.pop_back();
    check.Is(Read(cut), Refusal::Truncated, "a byte short");
    Data other = good;
    other[0] = 'X';
    check.Is(Read(other), Refusal::BadMagic, "another magic");
    other = good;
    other[4] = 2;
    check.Is(Read(other), Refusal::BadVersion, "another version");
    check.Is(Read(Data(kFileMaxBytes + 1, 0)), Refusal::TooLarge, "a file over 15 MiB");
    check.Is(Read(File({cfg})), Refusal::NoObj, "no obj");
    check.Is(Read(File({})), Refusal::TooManyEntries, "no entry");
    Data crowded = good;
    crowded[6] = 41;
    check.Is(Read(crowded), Refusal::TooManyEntries, "41 entries");
    check.Is(Read(File({obj, Picture8("a", dot, static_cast<Role>(7))})), Refusal::BadRole, "a role of 7");
    Entry named = mtl;
    named.name = "m";
    check.Is(Read(File({obj, named})), Refusal::BadName, "a text with a name");
    check.Is(Read(File({obj, Picture8("..\\a", dot)})), Refusal::BadName, "a texture name that is a path");

    Entry bomb = obj;
    PackText(std::string(1u << 20, '\n'), bomb.packed);
    check.Is(Read(File({bomb})), Refusal::Bomb, "a deflate bomb");
    Entry wrong = obj;
    ++wrong.rawBytes;
    check.Is(Read(File({wrong})), Refusal::Short, "a stream shorter than announced");
    wrong = obj;
    wrong.packed.push_back(0);
    check.Is(Read(File({wrong})), Refusal::BadStream, "bytes behind the stream");
    wrong = mtl;
    wrong.rawBytes = 70000;
    check.Is(Read(File({obj, wrong})), Refusal::TooLarge, "an mtl announced over its bound");
    check.Is(Read(File({Text(Role::Obj, kRawObj)})), Refusal::NotCanonical, "an obj not as its reader writes it");
    check.Is(Read(File({obj, Text(Role::Cfg, "foo=1\n")})), Refusal::NotCanonical, "a cfg with an unknown line");
    check.Is(Read(File({obj, mtl})), Refusal::MtlMismatch, "an mtl the obj does not name");
    check.Is(Read(File({Text(Role::Obj, "mtllib m.mtl\n" + std::string(kObj))})), Refusal::MtlMismatch,
             "an mtllib line with no mtl");
    check.Is(Read(File({Text(Role::Obj, "usemtl \\..\\x\n")})), Refusal::BadName, "the obj's own rules hold in the file");

    check.Is(Read(File({obj, Picture8("a", Png({1, 1, 8, 2, 0}, {0, 1, 2, 3}))})), Refusal::BadHeader,
             "a texture not of the pinned layout");
    check.Is(Read(File({obj, Picture8("a", Zeros(2049, 1))})), Refusal::ImageSize, "a texture side of 2049");
    check.Is(Read(File({obj, Picture8("a", Png({1, 1, 8, 6, 0}, Data(1u << 16, 0)))})), Refusal::Bomb,
             "a texture that inflates past its size");
    check.Is(Read(File({obj, Picture8("a", Zeros(kTextureMaxSide, 1))})), Refusal::None, "a texture side of 2048");
    // The sum is judged from the headers, before the texts: a header alone says the size, and the obj behind it, not as
    // its reader writes it, answers once the pictures have passed.
    const Data square = Png({kTextureMaxSide, kTextureMaxSide, 8, 6, 0}, {0});
    std::vector<Entry> full = {Text(Role::Obj, kRawObj), Picture8("a", square), Picture8("b", square),
                               Picture8("c", square), Picture8("d", square)};
    check.Is(Read(File(full)), Refusal::NotCanonical, "textures of 16,777,216 pixels pass the sum");
    full.push_back(Picture8("e", Zeros(1, 1)));
    check.Is(Read(File(full)), Refusal::TooManyPixels, "and one pixel over does not");
}

}  // namespace coop::printer_model::selftest
