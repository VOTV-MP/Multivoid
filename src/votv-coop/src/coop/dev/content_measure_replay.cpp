// coop/dev/content_measure_replay.cpp -- the measure drill's replay of a recorded stroke through our own canvas.
//
// The routine is the whiteboard ubergraph's draw done by us: the segment's state
// members are written to the board, the game's makeTris builds its two triangles, and the pen's material draws them into a
// canvas we opened on the board's render target. Seams: ue_wrap/actors/whiteboard (every engine call here).

#include "content_measure_detail.h"

#include "ue_wrap/actors/whiteboard.h"

#include <windows.h>

#include <cmath>

namespace coop::dev::content_measure::detail {
namespace {

// UKismetMathLibrary::Normal2D then GetRotated2D(.., 90), in the engine's own float steps: FVector2D::GetSafeNormal scales by
// 1/sqrt of the square sum above SMALL_NUMBER (1e-8), and GetRotated takes sin and cos of degrees times PI/180.
void Rotate90Normal(float dx, float dy, float out[2]) {
    float nx = 0.f, ny = 0.f;
    const float sq = dx * dx + dy * dy;
    if (sq > 1e-8f) {
        const float scale = 1.0f / std::sqrt(sq);
        nx = dx * scale;
        ny = dy * scale;
    }
    const float rad = 90.f * (3.1415926535897932f / 180.f);
    const float s = std::sin(rad), c = std::cos(rad);
    out[0] = c * nx - s * ny;
    out[1] = s * nx + c * ny;
}

float RoundU16(float v) {
    const long r = std::lround(v);
    return static_cast<float>(r < 0 ? 0 : r > 65535 ? 65535 : r);
}

double NowMs() {
    static LARGE_INTEGER freq = [] { LARGE_INTEGER f; ::QueryPerformanceFrequency(&f); return f; }();
    LARGE_INTEGER t;
    ::QueryPerformanceCounter(&t);
    return 1000.0 * static_cast<double>(t.QuadPart) / static_cast<double>(freq.QuadPart);
}

// One segment: state in, triangles out, drawn. False when any engine call refused.
bool DrawSeg(void* board, const WB::Canvas& canvas, void* material, const WB::StrokeState& st, float size) {
    ue_wrap::field_io::TArrayView tris{};
    if (!WB::WriteState(board, st) || !WB::MakeTris(board, size, tris)) return false;
    const bool drawn = WB::DrawTris(canvas, material, tris);
    WB::FreeTris(tris);
    return drawn;
}

}  // namespace

bool Replay(void* board, void* pen, const std::vector<Seg>& segs, Mode mode, double& msPerSeg) {
    msPerSeg = 0.0;
    void* const material = WB::PenMaterialOf(pen);
    WB::Canvas canvas;
    if (segs.empty() || !material || !WB::BeginCanvas(board, canvas)) return false;
    const bool rounded = mode == Mode::U16;
    WB::StrokeState carry = segs[0].st;
    if (rounded) {
        for (float& v : carry.lastPos) v = RoundU16(v);
    }
    double spent = 0.0;
    bool ok = true;
    for (const Seg& s : segs) {
        WB::StrokeState st = s.st;
        if (mode != Mode::F32) {
            st.lastPos[0] = carry.lastPos[0];
            st.lastPos[1] = carry.lastPos[1];
            st.vec2[0] = carry.vec2[0];
            st.vec2[1] = carry.vec2[1];
            for (int i = 0; i < 2; ++i) st.pointLoc[i] = rounded ? RoundU16(s.st.pointLoc[i]) : s.st.pointLoc[i];
            Rotate90Normal(st.pointLoc[0] - st.lastPos[0], st.pointLoc[1] - st.lastPos[1], st.vec1);
        }
        const double t0 = NowMs();
        ok = DrawSeg(board, canvas, material, st, s.size) && ok;
        spent += NowMs() - t0;
        carry = st;
        carry.lastPos[0] = st.pointLoc[0];
        carry.lastPos[1] = st.pointLoc[1];
        carry.vec2[0] = st.vec1[0];
        carry.vec2[1] = st.vec1[1];
    }
    ok = WB::EndCanvas(board, canvas) && ok;
    msPerSeg = spent / static_cast<double>(segs.size());
    return ok;
}

bool ReplayNested(void* board, void* pen, const std::vector<Seg>& segs, void* other) {
    void* const material = WB::PenMaterialOf(pen);
    WB::Canvas canvas;
    if (segs.size() < 2 || !material || !WB::BeginCanvas(board, canvas)) return false;
    const size_t half = segs.size() / 2;
    bool ok = true;
    for (size_t i = 0; i < segs.size(); ++i) {
        if (other && i == half) ok = DrawOne(other, pen, segs[0]) && ok;
        ok = DrawSeg(board, canvas, material, segs[i].st, segs[i].size) && ok;
    }
    return WB::EndCanvas(board, canvas) && ok;
}

bool ReplayFromPoints(void* board, void* pen, const std::vector<Seg>& segs, FirstVec2 first) {
    constexpr float kPenSize = 2.f;   // the ubergraph's makeTris(2, ..) of a pen that is not erasing
    void* const material = WB::PenMaterialOf(pen);
    WB::Canvas canvas;
    if (segs.empty() || !material || !WB::BeginCanvas(board, canvas)) return false;
    WB::StrokeState st{};
    for (int i = 0; i < 2; ++i) st.lastPos[i] = segs[0].st.lastPos[i];
    bool ok = true;
    for (size_t n = 0; n < segs.size(); ++n) {
        for (int i = 0; i < 2; ++i) st.pointLoc[i] = segs[n].st.pointLoc[i];
        Rotate90Normal(st.pointLoc[0] - st.lastPos[0], st.pointLoc[1] - st.lastPos[1], st.vec1);
        if (n == 0) {
            for (int i = 0; i < 2; ++i) st.vec2[i] = first == FirstVec2::Vec1 ? st.vec1[i] : 0.f;
        }
        ok = DrawSeg(board, canvas, material, st, kPenSize) && ok;
        for (int i = 0; i < 2; ++i) {
            st.lastPos[i] = st.pointLoc[i];
            st.vec2[i] = st.vec1[i];
        }
    }
    return WB::EndCanvas(board, canvas) && ok;
}

bool ReplaySharedCanvas(void* board, void* pen, const std::vector<Seg>& segs, bool remoteBatch) {
    void* const material = WB::PenMaterialOf(pen);
    WB::Canvas canvas;
    if (segs.size() < 2 || !material || !WB::BeginCanvas(board, canvas)) return false;
    const size_t half = segs.size() / 2;
    bool ok = true;
    for (size_t i = 0; i < half; ++i) ok = DrawSeg(board, canvas, material, segs[i].st, segs[i].size) && ok;
    WB::StrokeState saved{};
    if (remoteBatch) ok = WB::ReadState(board, saved) && ok;
    for (size_t i = half; i < segs.size(); ++i) ok = DrawSeg(board, canvas, material, segs[i].st, segs[i].size) && ok;
    if (remoteBatch) ok = WB::WriteState(board, saved) && ok;
    return WB::EndCanvas(board, canvas) && ok;
}

bool DrawOne(void* board, void* pen, const Seg& seg) { return DrawOneWith(board, WB::PenMaterialOf(pen), seg); }

bool DrawOneWith(void* board, void* material, const Seg& seg) { return DrawOneOn(board, WB::RtOf(board), material, seg); }

bool DrawOneOn(void* board, void* rt, void* material, const Seg& seg) {
    WB::Canvas canvas;
    if (!material || !WB::BeginCanvasOn(board, rt, canvas)) return false;
    const bool ok = DrawSeg(board, canvas, material, seg.st, seg.size);
    return WB::EndCanvas(board, canvas) && ok;
}

}  // namespace coop::dev::content_measure::detail
