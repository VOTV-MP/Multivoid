// coop/dev/content_measure_formats_walk.cpp -- the format arm's two pure walks: a PNG's chunks and a JPEG's segments, each said as
// the text a MEASURE line carries. They read bytes and touch nothing else; the header's declarations are in
// content_measure_detail.h.

#include "content_measure_detail.h"

#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <string>

namespace coop::dev::content_measure::detail {
namespace {

constexpr size_t kFactRoom = 380;   // Fact's buffer is 400 characters

uint32_t Be32(const uint8_t* p) {
    return (static_cast<uint32_t>(p[0]) << 24) | (static_cast<uint32_t>(p[1]) << 16) | (static_cast<uint32_t>(p[2]) << 8) | p[3];
}
uint32_t Be16(const uint8_t* p) { return (static_cast<uint32_t>(p[0]) << 8) | p[1]; }

std::string Fmt(const char* fmt, ...) {
    char buf[200];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    return buf;
}

// ---- the PNG chunk walk ---------------------------------------------------------------------------------------------------

struct Chunk {
    char type[5];
    uint32_t len;
};
struct PngInfo {
    bool signature = false, iend = false, truncated = false;
    PngHead head;
    size_t after = 0;   // bytes past the end of IEND's chunk
    std::vector<Chunk> chunks;
};

PngInfo WalkPng(const std::vector<uint8_t>& f) {
    static const uint8_t sig[8] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    PngInfo out;
    if (f.size() < 8 || std::memcmp(f.data(), sig, 8) != 0) return out;
    out.signature = true;
    size_t pos = 8;
    while (pos < f.size()) {
        if (pos + 12 > f.size()) { out.truncated = true; break; }
        Chunk c{};
        c.len = Be32(f.data() + pos);
        std::memcpy(c.type, f.data() + pos + 4, 4);
        if (pos + 12 + static_cast<size_t>(c.len) > f.size()) { out.truncated = true; break; }
        if (std::memcmp(c.type, "IHDR", 4) == 0 && c.len >= 13) {
            const uint8_t* d = f.data() + pos + 8;
            out.head.ok = true;
            out.head.w = Be32(d);
            out.head.h = Be32(d + 4);
            out.head.depth = d[8];
            out.head.colour = d[9];
            out.head.interlace = d[12];
        }
        out.chunks.push_back(c);
        pos += 12 + static_cast<size_t>(c.len);
        if (std::memcmp(c.type, "IEND", 4) == 0) {
            out.iend = true;
            out.after = f.size() - pos;
            break;
        }
    }
    return out;
}

// ---- the JPEG segment walk ------------------------------------------------------------------------------------------------

struct Segment {
    uint8_t marker;
    uint32_t len;        // the segment's length field (it counts itself); 0 for a marker with none
    size_t ecs;          // an SOS's entropy-coded bytes that follow it
};
struct JpegInfo {
    bool soi = false, eoi = false, truncated = false, sof = false;
    uint8_t sofMarker = 0, precision = 0, comps = 0;
    uint32_t w = 0, h = 0;
    std::string sampling;   // each component: id and its horizontal x vertical sampling factors
    int sos = 0, rst = 0;
    size_t after = 0;       // bytes past EOI
    std::vector<Segment> segs;
};

bool IsSof(uint8_t m) { return m >= 0xC0 && m <= 0xCF && m != 0xC4 && m != 0xC8 && m != 0xCC; }

JpegInfo WalkJpeg(const std::vector<uint8_t>& f) {
    JpegInfo out;
    const size_t n = f.size();
    if (n < 2 || f[0] != 0xFF || f[1] != 0xD8) return out;
    out.soi = true;
    out.segs.push_back({0xD8, 0, 0});
    size_t pos = 2;
    while (pos < n) {
        if (f[pos] != 0xFF) { out.truncated = true; break; }
        while (pos + 1 < n && f[pos + 1] == 0xFF) ++pos;   // fill bytes
        if (pos + 1 >= n) { out.truncated = true; break; }
        const uint8_t m = f[pos + 1];
        pos += 2;
        if (m == 0xD9) {
            out.eoi = true;
            out.segs.push_back({m, 0, 0});
            out.after = n - pos;
            break;
        }
        if (m == 0x01 || (m >= 0xD0 && m <= 0xD8)) {
            out.segs.push_back({m, 0, 0});
            continue;
        }
        if (pos + 2 > n) { out.truncated = true; break; }
        const uint32_t len = Be16(f.data() + pos);
        if (len < 2 || pos + len > n) { out.truncated = true; break; }
        const uint8_t* d = f.data() + pos + 2;
        if (IsSof(m) && len >= 8 && !out.sof) {
            out.sof = true;
            out.sofMarker = m;
            out.precision = d[0];
            out.h = Be16(d + 1);
            out.w = Be16(d + 3);
            out.comps = d[5];
            for (uint8_t c = 0; c < out.comps && 6u + 3u * (c + 1u) <= len - 2u; ++c) {
                const uint8_t* p = d + 6 + 3 * c;
                out.sampling += Fmt("%s%u:%ux%u", c ? " " : "", p[0], p[1] >> 4, p[1] & 15);
            }
        }
        pos += len;
        Segment seg{m, len, 0};
        if (m == 0xDA) {
            ++out.sos;
            const size_t from = pos;
            while (pos < n) {
                if (f[pos] != 0xFF) { ++pos; continue; }
                if (pos + 1 >= n) break;
                const uint8_t next = f[pos + 1];
                if (next == 0x00) pos += 2;
                else if (next >= 0xD0 && next <= 0xD7) { ++out.rst; pos += 2; }
                else if (next == 0xFF) ++pos;
                else break;
            }
            seg.ecs = pos - from;
        }
        out.segs.push_back(seg);
    }
    return out;
}

std::string MarkerName(uint8_t m) {
    if (m == 0xD8) return "SOI";
    if (m == 0xD9) return "EOI";
    if (m == 0xDA) return "SOS";
    if (m == 0xDB) return "DQT";
    if (m == 0xC4) return "DHT";
    if (m == 0xDD) return "DRI";
    if (m == 0xFE) return "COM";
    if (m >= 0xE0) return Fmt("APP%u", m - 0xE0u);
    if (m >= 0xD0 && m <= 0xD7) return Fmt("RST%u", m - 0xD0u);
    if (IsSof(m)) return Fmt("SOF%u", m - 0xC0u);
    return Fmt("0xFF%02X", m);
}

}  // namespace

PngHead PngHeaderOf(const std::vector<uint8_t>& file) { return WalkPng(file).head; }

// The chunk types in order, each with its length; a run of one type is one entry with the count and the total.
std::string PngChunkList(const std::vector<uint8_t>& file) {
    const PngInfo p = WalkPng(file);
    if (!p.signature) return "not a PNG";
    std::string s;
    for (size_t i = 0; i < p.chunks.size();) {
        size_t j = i;
        uint64_t total = 0;
        while (j < p.chunks.size() && std::memcmp(p.chunks[j].type, p.chunks[i].type, 4) == 0) total += p.chunks[j++].len;
        if (!s.empty()) s += ", ";
        if (j - i == 1) s += Fmt("%s %u", p.chunks[i].type, p.chunks[i].len);
        else s += Fmt("%s x%zu (%llu B in all)", p.chunks[i].type, j - i, static_cast<unsigned long long>(total));
        i = j;
    }
    if (p.truncated) s += ", TRUNCATED";
    if (!p.iend) s += ", no IEND";
    else if (p.after) s += Fmt(", %zu B after IEND", p.after);
    return s;
}

std::string JpegSegmentList(const std::vector<uint8_t>& file) {
    const JpegInfo j = WalkJpeg(file);
    if (!j.soi) return Fmt("%zu bytes; not a JPEG", file.size());
    std::string s = Fmt("%zu bytes; ", file.size());
    for (size_t i = 0; i < j.segs.size(); ++i) {
        const Segment& g = j.segs[i];
        if (i) s += ", ";
        s += MarkerName(g.marker);
        if (g.len) s += Fmt(" %u", g.len);
        if (g.marker == 0xDA) s += Fmt(" (+%zu B scan)", g.ecs);
    }
    if (j.sof) s += Fmt("; %s precision %u, %ux%u, %u components (%s)", MarkerName(j.sofMarker).c_str(), j.precision, j.w, j.h, j.comps,
                        j.sampling.c_str());
    s += Fmt("; %d SOS, %d RST", j.sos, j.rst);
    if (j.eoi) s += Fmt("; %zu B after EOI", j.after);
    else s += "; no EOI";
    if (j.truncated) s += "; TRUNCATED";
    return s;
}

// A list longer than a Fact line holds is cut and says by how much.
std::string ClipFact(const std::string& s) {
    if (s.size() <= kFactRoom) return s;
    return s.substr(0, kFactRoom) + Fmt("... (+%zu chars)", s.size() - kFactRoom);
}

}  // namespace coop::dev::content_measure::detail
