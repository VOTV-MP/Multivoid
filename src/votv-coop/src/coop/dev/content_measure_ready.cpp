// coop/dev/content_measure_ready.cpp -- the measure drill's fresh-board arms: when a new board can be drawn on, and whether its
// texture's render-resource pointer says so.
//
// A board's render target is made by its own makeRT. Every arm spawns a board, waits for its render target, lets a number of
// ticks pass, draws ONE fixed segment through our routine, settles, and reads the board once. No arm reads a board before its
// draw: a read may itself bring the render resource up, which is the thing measured. The ink is the after-read against a blank
// reference, one board read after the same settle with nothing drawn on it. The three reference arms read their board before the
// draw (the recipe that inked in earlier runs) and give boards known to hold ink.
// Seams: ue_wrap/actors/whiteboard (the render target, the draw), ue_wrap/core/safe_read, ue_wrap/core/sig_scan (the image).

// The resource pointer: UTexture's render resource is not a reflected member, and the dumps name UTexture's members to 0x98
// and the next class's from 0x178. Every 8-byte slot between is read at the render target's appearance, at the draw and at the
// settle (before the read), and classified null, a vtable pointer (it points at a qword inside the game's image: a C++ object)
// or other. The Resource candidate is the slot that is a vtable pointer, with a different value per board, on every inked
// board. Every read of memory behind a guessed slot goes through ue_wrap's SafeReadBytes.

#include "content_measure_detail.h"

#include "ue_wrap/core/safe_read.h"
#include "ue_wrap/core/sig_scan.h"

#include <windows.h>

#include <cstdio>
#include <string>
#include <vector>

namespace coop::dev::content_measure::detail {
namespace {

constexpr int kSlot = 2;                 // the ring slot a fresh board stands at
constexpr float kSize = 2.f;             // the segment's size parameter
constexpr int kAfterInking = 30;         // ticks past the first inking offset that board A is given
constexpr int kProbeBegin = 0x98;        // UTexture's last reflected byte
constexpr int kProbeEnd = 0x178;         // the next class's first member
constexpr int kSlots = (kProbeEnd - kProbeBegin) / 8;
constexpr int kBody = 0x40;              // the bytes of a resource object kept
constexpr int kMinBoards = 3;            // inked boards the offset must hold on

enum class Kind : uint8_t { Blank, Fresh, Ref };
struct Arm {
    Kind kind;
    int offset;                          // ticks after the render target appeared that the arm acts at
};
// The blank arm is first: it is the reference every later read is compared with.
constexpr Arm kArms[] = {{Kind::Blank, kSettleFrames}, {Kind::Fresh, 0}, {Kind::Fresh, 1}, {Kind::Fresh, 2}, {Kind::Fresh, 5},
                         {Kind::Fresh, 30}, {Kind::Ref, 5}, {Kind::Ref, 5}, {Kind::Ref, 5}};
constexpr int kArmCount = static_cast<int>(sizeof(kArms) / sizeof(kArms[0]));
constexpr int kLastFreshOffset = 30;

enum class Slot : uint8_t { Null, Vtable, Other };

struct Snap {
    bool ok = false;
    uint64_t v[kSlots] = {};
    Slot kind[kSlots] = {};
    uint64_t vt[kSlots] = {};            // a vtable slot's pointee's first qword
    bool bodyOk[kSlots] = {};
    uint8_t body[kSlots][kBody] = {};
};

struct Rec {
    Snap a, d, s;                        // at the render target's appearance, at the draw, at the settle before the read
    bool drew = false;
    bool read = false;                   // the ink was measured
    int64_t px = 0;
    const char* why = "";
};

enum class Ph : uint8_t { Spawn, Wait, Age, Settle };

Ph g_ph = Ph::Spawn;
int g_i = 0, g_age = 0, g_settle = 0;
uint64_t g_since = 0;
Board g_f;
WB::Image g_blank;
Rec g_rec[kArmCount];
int g_gate = 0;

uint64_t Now() { return ::GetTickCount64(); }

std::string Label(int i) {
    char buf[40];
    switch (kArms[i].kind) {
    case Kind::Blank: return "blank";
    case Kind::Fresh: std::snprintf(buf, sizeof(buf), "fresh offset %d", kArms[i].offset); return buf;
    case Kind::Ref: std::snprintf(buf, sizeof(buf), "reference %d", i - 5); return buf;
    }
    return "";
}

// ---- the render target's slots ----------------------------------------------------------------------------------------

void Take(Board& b, Snap& s) {
    s = Snap{};
    const uint8_t* const rt = static_cast<const uint8_t*>(WB::RtOf(Surface(b)));
    uintptr_t base = 0;
    size_t size = 0;
    ue_wrap::MainModuleRange(base, size);
    if (!rt || !ue_wrap::SafeReadBytes(rt + kProbeBegin, s.v, sizeof(s.v))) return;
    for (int i = 0; i < kSlots; ++i) {
        const uint64_t p = s.v[i];
        s.kind[i] = Slot::Other;
        if (!p) {
            s.kind[i] = Slot::Null;
            continue;
        }
        uint64_t q = 0;
        if (p < 0x10000 || p > 0x7FFFFFFFFFFFull || (p & 7) || !ue_wrap::SafeReadBytes(reinterpret_cast<const void*>(p), &q, 8)) continue;
        if (q < base || q >= base + size) continue;
        s.kind[i] = Slot::Vtable;
        s.vt[i] = q;
        s.bodyOk[i] = ue_wrap::SafeReadBytes(reinterpret_cast<const void*>(p), s.body[i], kBody);
    }
    s.ok = true;
}

std::string Kinds(const Snap& s) {
    std::string out;
    for (int i = 0; i < kSlots; ++i) out += !s.ok ? '-' : s.kind[i] == Slot::Null ? 'n' : s.kind[i] == Slot::Vtable ? 'V' : 'o';
    return out;
}

std::string Hex(const std::vector<int>& offsets) {
    std::string out;
    char buf[16];
    for (const int o : offsets) {
        std::snprintf(buf, sizeof(buf), "%s0x%X", out.empty() ? "" : " ", o);
        out += buf;
    }
    return out;
}

bool Inked(const Rec& r) { return r.read && r.px > 0; }

// ---- the arms ---------------------------------------------------------------------------------------------------------

bool Draw(void* surface, void* pen, const char*& why) {
    Seg seg{};
    if (!FixedSegment(surface, kSize, seg, why)) return false;
    if (!DrawOne(surface, pen, seg)) {
        why = "the draw's engine calls did not all run";
        return false;
    }
    return true;
}

void BlankFact() {
    Rgba dec;
    const uint8_t* px = g_blank.bytes.data();
    size_t n = g_blank.bytes.size();
    char size[48] = "";
    if (!g_blank.raw) {
        const char* why = "";
        if (!DecodePng(g_blank.bytes, dec, why)) {
            Fact("wb.fresh_blank_read", "UNMEASURABLE (%s)", why);
            return;
        }
        px = dec.px.data();
        n = dec.px.size();
        std::snprintf(size, sizeof(size), "%dx%d, ", dec.w, dec.h);
    }
    int64_t differ = 0;
    for (size_t i = 4; i + 4 <= n; i += 4)
        if (px[i] != px[0] || px[i + 1] != px[1] || px[i + 2] != px[2] || px[i + 3] != px[3]) ++differ;
    Fact("wb.fresh_blank_read", "%s%s%zu pixels, first pixel %02X %02X %02X %02X, %lld differ from it", g_blank.raw ? "raw, " : "",
         size, n / 4, px[0], px[1], px[2], px[3], static_cast<long long>(differ));
}

// The slot that is a vtable pointer on every inked board, with a value of its own per board; -1 and `why` otherwise.
int ResourceSlot(const std::vector<const Rec*>& inked, std::string& why) {
    char buf[160];
    if (static_cast<int>(inked.size()) < kMinBoards) {
        std::snprintf(buf, sizeof(buf), "%zu boards inked, %d are needed", inked.size(), kMinBoards);
        why = buf;
        return -1;
    }
    std::vector<int> every, own;
    for (int i = 0; i < kSlots; ++i) {
        bool all = true, differs = false;
        for (const Rec* r : inked) {
            all = all && r->s.kind[i] == Slot::Vtable;
            differs = differs || r->s.v[i] != inked[0]->s.v[i];
        }
        if (all) every.push_back(kProbeBegin + 8 * i);
        if (all && differs) own.push_back(kProbeBegin + 8 * i);
    }
    if (every.empty()) {
        why = "no slot from 0x98 to 0x178 is a vtable pointer on every inked board";
        return -1;
    }
    if (own.empty()) {
        why = "the vtable-pointer slots (" + Hex(every) + ") hold one pointer on every board, so none is per texture";
        return -1;
    }
    if (own.size() > 1) {
        why = "several per-texture vtable-pointer slots: " + Hex(own);
        return -1;
    }
    return (own[0] - kProbeBegin) / 8;
}

std::string InkText(const Rec& r) {
    char buf[160];
    if (r.read) std::snprintf(buf, sizeof(buf), "%lld px", static_cast<long long>(r.px));
    else std::snprintf(buf, sizeof(buf), "UNMEASURABLE (%s)", r.why);
    return buf;
}

const char* PtrAt(const Snap& s, int slot) { return !s.ok ? "unread" : s.kind[slot] == Slot::Null ? "null" : "set"; }

void RhiFact(int slot) {
    if (slot < 0) {
        Fact("wb.rhi_ready_predicts_ink", "UNMEASURABLE (no resource offset)");
        return;
    }
    std::vector<const Rec*> arms;
    int inked = 0;
    for (int i = 0; i < kArmCount; ++i) {
        const Rec& r = g_rec[i];
        if (kArms[i].kind == Kind::Blank || !r.read || !r.d.ok || r.d.kind[slot] != Slot::Vtable || !r.d.bodyOk[slot]) continue;
        arms.push_back(&r);
        if (Inked(r)) ++inked;
    }
    if (arms.empty()) {
        Fact("wb.rhi_ready_predicts_ink", "UNMEASURABLE (the resource pointer is null or unreadable at the draw on every arm)");
        return;
    }
    const int blank = static_cast<int>(arms.size()) - inked;
    if (inked == 0 || blank == 0) {
        Fact("wb.rhi_ready_predicts_ink", "UNMEASURABLE (all %zu arms with the resource set ended %s: nothing separates a ready "
                                          "resource from an unready one)", arms.size(), inked ? "inked" : "blank");
        return;
    }
    // A byte of the resource object, at the draw, that is non-zero exactly when the arm inked.
    std::vector<int> follows;
    for (int k = 0; k < kBody; ++k) {
        bool all = true;
        for (const Rec* r : arms) all = all && ((r->d.body[slot][k] != 0) == Inked(*r));
        if (all) follows.push_back(k);
    }
    if (follows.empty())
        Fact("wb.rhi_ready_predicts_ink", "not (no byte in the first 0x%X of the resource object follows the ink across %zu arms: "
                                          "%d inked, %d blank)", kBody, arms.size(), inked, blank);
    else
        Fact("wb.rhi_ready_predicts_ink", "exact (byte %s of the resource object, across %zu arms: %d inked, %d blank)",
             Hex(follows).c_str(), arms.size(), inked, blank);
}

void Report() {
    BlankFact();
    for (int i = 1; i < kArmCount; ++i)
        Note("%s: slots 0x98..0x170 at creation %s, at draw %s, at settle %s", Label(i).c_str(), Kinds(g_rec[i].a).c_str(),
             Kinds(g_rec[i].d).c_str(), Kinds(g_rec[i].s).c_str());
    int first = -1, unmeasured = 0;
    const char* why = "";
    for (int i = 0; i < kArmCount; ++i) {
        if (kArms[i].kind != Kind::Fresh) continue;
        if (Inked(g_rec[i]) && first < 0) first = kArms[i].offset;
        if (!g_rec[i].read) {
            ++unmeasured;
            why = g_rec[i].why;
        }
    }
    if (first >= 0) Fact("wb.fresh_rt_first_inking_frame", "%d", first);
    else if (unmeasured > 0)
        Fact("wb.fresh_rt_first_inking_frame", "UNMEASURABLE (%d offsets could not be drawn or read: %s)", unmeasured, why);
    else Fact("wb.fresh_rt_first_inking_frame", "none (no offset from 0 to %d frames inked)", kLastFreshOffset);
    g_gate = (first >= 0 ? first : kLastFreshOffset) + kAfterInking;

    std::vector<const Rec*> inked;
    for (int i = 1; i < kArmCount; ++i)
        if (Inked(g_rec[i]) && g_rec[i].s.ok) inked.push_back(&g_rec[i]);
    std::string unread;
    const int slot = ResourceSlot(inked, unread);
    if (slot < 0) {
        Fact("wb.resource_offset", "UNMEASURABLE (%s)", unread.c_str());
        Fact("wb.resource_at_creation", "UNMEASURABLE (no resource offset)");
        Fact("wb.resource_predicts_ink", "UNMEASURABLE (no resource offset)");
        for (int i = 1; i < kArmCount; ++i) Note("%s: inked %s", Label(i).c_str(), InkText(g_rec[i]).c_str());
        RhiFact(slot);
        return;
    }
    Fact("wb.resource_offset", "0x%X (confirmed on %zu boards)", kProbeBegin + 8 * slot, inked.size());
    uintptr_t base = 0;
    size_t size = 0;
    ue_wrap::MainModuleRange(base, size);
    bool sameVtable = true;
    for (const Rec* r : inked) sameVtable = sameVtable && r->s.vt[slot] == inked[0]->s.vt[slot];
    Fact("wb.resource_vtable_rva", "0x%llX (%s)", static_cast<unsigned long long>(inked[0]->s.vt[slot] - base),
         sameVtable ? "the same on every inked board" : "differs between inked boards");

    int set = 0, total = 0;
    for (int i = 1; i < kArmCount; ++i) {
        if (!g_rec[i].a.ok) continue;
        ++total;
        if (g_rec[i].a.kind[slot] != Slot::Null) ++set;
    }
    if (total == 0) Fact("wb.resource_at_creation", "UNMEASURABLE (no render target's slots were read at its appearance)");
    else if (set == total) Fact("wb.resource_at_creation", "set");
    else if (set == 0) Fact("wb.resource_at_creation", "null");
    else Fact("wb.resource_at_creation", "mixed (set on %d of %d boards)", set, total);

    std::string wrong;
    int arms = 0, ink = 0, blank = 0;
    for (int i = 1; i < kArmCount; ++i) {
        const Rec& r = g_rec[i];
        Note("%s: resource at draw=%s, inked %s", Label(i).c_str(), PtrAt(r.d, slot), InkText(r).c_str());
        if (!r.read || !r.d.ok) continue;
        ++arms;
        (Inked(r) ? ink : blank) += 1;
        if ((r.d.kind[slot] != Slot::Null) != Inked(r)) wrong += (wrong.empty() ? "" : ", ") + Label(i);
        if (r.a.ok && r.s.ok && r.a.kind[slot] == Slot::Vtable && r.s.kind[slot] == Slot::Vtable && r.a.bodyOk[slot] && r.s.bodyOk[slot]) {
            std::vector<int> changed;
            for (int k = 0; k < kBody; ++k)
                if (r.a.body[slot][k] != r.s.body[slot][k]) changed.push_back(k);
            if (changed.size() > 12) changed.resize(12);
            Note("%s: the resource object's first 0x%X bytes %s between creation and settle%s%s", Label(i).c_str(), kBody,
                 r.a.v[slot] != r.s.v[slot] ? "were REPLACED" : changed.empty() ? "did not change" : "changed",
                 changed.empty() ? "" : " at ", Hex(changed).c_str());
        }
    }
    if (arms == 0) Fact("wb.resource_predicts_ink", "UNMEASURABLE (no arm was both read and snapshotted)");
    else if (wrong.empty()) Fact("wb.resource_predicts_ink", "exact (%d arms: %d inked, %d blank)", arms, ink, blank);
    else Fact("wb.resource_predicts_ink", "not (%s)", wrong.c_str());
    RhiFact(slot);
}

// The arm is over: the board goes, the next arm starts, or the drill's part is reported.
int Advance() {
    Destroy(g_f);
    if (++g_i < kArmCount) {
        g_ph = Ph::Spawn;
        return 0;
    }
    Report();
    return 1;
}

// The tick the arm acts: the blank arm reads, the others draw.
int Act(void* pen, const char*& why) {
    Rec& r = g_rec[g_i];
    if (kArms[g_i].kind == Kind::Blank) {
        if (!ReadBoard(g_f, g_blank)) {
            why = "the blank board's read did not resolve";
            return -1;
        }
        return Advance();
    }
    if (kArms[g_i].kind == Kind::Ref && !ReadBoard(g_f, g_f.pre)) {
        r.why = "the read before the draw did not resolve";
        return Advance();
    }
    Take(g_f, r.d);
    r.drew = Draw(Surface(g_f), pen, r.why);
    if (!r.drew) return Advance();
    g_ph = Ph::Settle;
    g_settle = 0;
    return 0;
}

// The read, after the settle: against the blank reference.
int Finish() {
    Rec& r = g_rec[g_i];
    Take(g_f, r.s);
    if (!ReadBoard(g_f, g_f.post)) {
        r.why = "the read after the draw did not resolve";
    } else {
        const PixelDiff d = Compare(g_blank, g_f.post);
        r.read = d.ok;
        r.px = d.px;
        if (!d.ok) r.why = d.why;
    }
    Note("%s: inked %s", Label(g_i).c_str(), InkText(r).c_str());
    return Advance();
}

}  // namespace

bool FixedSegment(void* surface, float size, Seg& out, const char*& why) {
    int32_t rx = 0, ry = 0;
    if (!WB::ResolutionOf(surface, rx, ry)) {
        why = "the board's resolution did not read";
        return false;
    }
    // A segment across the middle: the state members are those the game's stroke writes for a horizontal move.
    out = Seg{};
    out.board = surface;
    out.ours = true;
    out.size = size;
    const float mid = static_cast<float>(ry) * 0.5f;
    out.st = WB::StrokeState{{static_cast<float>(rx) * 0.25f, mid}, {static_cast<float>(rx) * 0.75f, mid}, {0.f, 1.f}, {0.f, 1.f}};
    return true;
}

int StepReady(void* pen, const char*& why) {
    switch (g_ph) {
    case Ph::Spawn:
        if (!SpawnBoard(g_f, kSlot)) {
            why = "a whiteboard did not spawn";
            return -1;
        }
        g_ph = Ph::Wait;
        g_since = Now();
        return 0;
    case Ph::Wait:
        if (!Ready(g_f)) {
            if (Now() - g_since <= kWaitMs) return 0;
            why = "a fresh board's render target did not come within 30 s";
            return -1;
        }
        Take(g_f, g_rec[g_i].a);
        g_age = 0;
        if (kArms[g_i].offset == 0) return Act(pen, why);
        g_ph = Ph::Age;
        return 0;
    case Ph::Age:
        return ++g_age >= kArms[g_i].offset ? Act(pen, why) : 0;
    case Ph::Settle:
        return ++g_settle > kSettleFrames ? Finish() : 0;
    }
    return 0;
}

int ReadyGate() { return g_gate; }

}  // namespace coop::dev::content_measure::detail
