// coop/dev/content_proof_board.cpp -- the content drill's boards, its pen and its readback (see content_proof_detail.h).
//
// The ink is drawn by OUR canvas (content_measure's DrawOneWith) and never inside a stroke: the game's own canvas is open
// between a pen-down and a pen-up, and a second canvas opened then breaks the board (MEASURE nested_canvas). So a stroke is
// pen-down (the claim), pen-up (the lane arms its 600 ms debounce) and the ink a tick later, inside that debounce; the lane's
// capture, 600 ms and five frames on, reads the board with the ink on it. Seams: ue_wrap/actors/whiteboard (every engine call),
// content_measure's boards and pen (spawn, readiness), the whiteboard kind's drill accessors (a board by its key).

#include "content_proof_detail.h"

#include "content_measure_detail.h"  // co-located private header: SpawnBoard, SpawnPen, DrawOneWith

#include "coop/net/crc32.h"
#include "coop/object_content/content.h"
#include "coop/object_content/kinds/whiteboard.h"

#include "ue_wrap/actors/whiteboard.h"
#include "ue_wrap/core/cached_obj_ref.h"

#include <cmath>
#include <deque>

namespace coop::dev::content_proof::detail {
namespace {

namespace MD = coop::dev::content_measure::detail;
namespace WB = ue_wrap::whiteboard_draw;
namespace WBK = coop::object_content::whiteboard;

Key g_keys[kMaxBoards] = {};
MD::Board g_spawned[kMaxBoards];     // the host's own spawns
ue_wrap::CachedObjRef g_pen;

struct Step {
    Op op;
    int k;
    int variant;
};
std::deque<Step> g_steps;

uint32_t g_rng = 0x9E3779B9u;
float Rand01() {
    g_rng = g_rng * 1664525u + 1013904223u;
    return static_cast<float>((g_rng >> 8) & 0xFFFF) / 65536.f;
}

// A segment of the board's own geometry from (x0, y0) to (x1, y1): the normal of the step is the rotated unit direction, as
// the board's own ubergraph makes it, and the previous normal is the same one.
bool DrawRun(void* surface, float x0, float y0, float x1, float y1, float size) {
    void* const material = WB::PenMaterialOf(g_pen.Get());
    if (!surface || !material) return false;
    float dx = x1 - x0, dy = y1 - y0;
    const float len = std::sqrt(dx * dx + dy * dy);
    if (len < 1e-3f) return true;
    dx /= len;
    dy /= len;
    MD::Seg seg{};
    seg.board = surface;
    seg.ours = true;
    seg.size = size;
    seg.st = WB::StrokeState{{x0, y0}, {x1, y1}, {-dy, dx}, {-dy, dx}};
    return MD::DrawOneWith(surface, material, seg);
}

}  // namespace

void SetKey(int k, Key key) {
    if (k >= 0 && k < kMaxBoards) g_keys[k] = key;
}

Key KeyOfBoard(int k) { return k >= 0 && k < kMaxBoards ? g_keys[k] : 0; }

int BoardOfKey(Key key) {
    for (int i = 0; i < kMaxBoards; ++i)
        if (g_keys[i] != 0 && g_keys[i] == key) return i;
    // A joiner is told nothing before its world loads: in the claimjoin leg the one board it hears of is board 0.
    if (key != 0 && !IsHost() && CurrentLeg() == Leg::ClaimJoin && g_keys[0] == 0) {
        g_keys[0] = key;
        return 0;
    }
    return -1;
}

void* SurfaceOfBoard(int k) {
    const Key key = KeyOfBoard(k);
    return key != 0 ? WBK::drill::SurfaceOf(key) : nullptr;
}

bool SpawnBoards(int n) {
    for (int i = 0; i < n && i < kMaxBoards; ++i) {
        if (g_spawned[i].prop.Alive()) continue;
        if (!MD::SpawnBoard(g_spawned[i], i)) return false;
    }
    return EnsurePen();
}

bool BoardsKnown(int n) {
    for (int i = 0; i < n && i < kMaxBoards; ++i) {
        if (!MD::Ready(g_spawned[i])) return false;
        Key key = 0;
        if (!WBK::drill::KeyOf(MD::Surface(g_spawned[i]), key)) return false;
        SetKey(i, key);
    }
    return true;
}

bool EnsurePen() { return g_pen.Get() != nullptr || MD::SpawnPen(g_pen); }

bool PenDown(int k) {
    void* const s = SurfaceOfBoard(k);
    return s && EnsurePen() && WB::InitDraw(s, true, g_pen.Get());
}

bool PenUp(int k) {
    void* const s = SurfaceOfBoard(k);
    return s && WB::InitDraw(s, false, g_pen.Get());
}

bool CanvasOpenOn(int k) {
    bool canvas = false, active = false;
    void* const s = SurfaceOfBoard(k);
    return s && WB::ReadFlags(s, canvas, active) && canvas && active;
}

bool Ink(int k, int variant) {
    void* const s = SurfaceOfBoard(k);
    int32_t w = 0, h = 0;
    if (!s || !WB::ResolutionOf(s, w, h)) return false;
    const float y = static_cast<float>(h) * (0.12f + 0.09f * static_cast<float>(variant % 9));
    return DrawRun(s, static_cast<float>(w) * 0.1f, y, static_cast<float>(w) * 0.9f, y, 6.f);
}

bool InkMany(int k, int rows) {
    void* const s = SurfaceOfBoard(k);
    int32_t w = 0, h = 0;
    if (!s || !WB::ResolutionOf(s, w, h)) return false;
    bool ok = true;
    for (int i = 0; i < rows; ++i) {
        ok = DrawRun(s, Rand01() * static_cast<float>(w), Rand01() * static_cast<float>(h), Rand01() * static_cast<float>(w),
                     Rand01() * static_cast<float>(h), 2.f + Rand01() * 8.f) && ok;
    }
    return ok;
}

bool Readback(int k, std::vector<uint8_t>& png) {
    void* const s = SurfaceOfBoard(k);
    if (!s) return false;
    WB::FlushRenderThread();
    return WB::EncodeBoard(s, 1, 1, png) && !png.empty();
}

uint32_t CrcOf(const uint8_t* bytes, size_t len) { return coop::net::Crc32(bytes, len); }

void QueueStep(Op op, int k, int variant) { g_steps.push_back(Step{op, k, variant}); }

void ClearSteps() { g_steps.clear(); }

void RunSteps() {
    if (g_steps.empty()) return;
    const Step st = g_steps.front();
    g_steps.pop_front();
    switch (st.op) {
    case Op::Down:
        if (!PenDown(st.k)) Invalid("the pen-down on board %d did not run", st.k);
        return;
    case Op::Up: {
        // A board whose pen-down was cancelled or forced out has no canvas: it is not closed again, and its ink is not drawn.
        const bool open = CanvasOpenOn(st.k);
        if (open) PenUp(st.k);
        Ev done;
        done.code = PUpDone;
        done.k = st.k;
        done.aux = coop::object_content::WriteBusy(WBK::kKind, KeyOfBoard(st.k)) ? 1u : 0u;
        Emit(done);
        if (!open) {
            for (size_t i = 0; i < g_steps.size();) {
                if (g_steps[i].k == st.k) g_steps.erase(g_steps.begin() + static_cast<std::ptrdiff_t>(i));
                else ++i;
            }
        }
        return;
    }
    case Op::Ink:
        if (!Ink(st.k, st.variant)) Invalid("the ink on board %d did not draw", st.k);
        return;
    }
}

}  // namespace coop::dev::content_proof::detail
