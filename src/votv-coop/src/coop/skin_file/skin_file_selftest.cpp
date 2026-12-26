// coop/skin_file/skin_file_selftest.cpp -- the boot selftest of the skin file: six boxes on six bones with a 16 x 16
// picture pass; a file with one thing wrong meets that rule's word, for every rule but `Work`, whose refusal costs
// milliseconds; and the package and pak built of the good body on a made-up skeleton are the reference bytes. No file
// is read from disk.

#include "coop/skin_file/skin_file.h"
#include "coop/skin_file/skin_file_build.h"

#include "coop/net/sha256.h"
#include "ue_wrap/core/log.h"

#include <chrono>
#include <mutex>
#include <string>
#include <string_view>

namespace coop::skin_file {

namespace {

// The formula body's picture: red rises across, green down, 16 x 16, as a PNG. Its bytes are part of the body's id.
constexpr uint8_t kPicture[] = {
    0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a, 0x00, 0x00, 0x00, 0x0d, 0x49, 0x48, 0x44, 0x52,
    0x00, 0x00, 0x00, 0x10, 0x00, 0x00, 0x00, 0x10, 0x08, 0x06, 0x00, 0x00, 0x00, 0x1f, 0xf3, 0xff,
    0x61, 0x00, 0x00, 0x01, 0x27, 0x49, 0x44, 0x41, 0x54, 0x78, 0xda, 0x15, 0xcc, 0xc1, 0x80, 0x45,
    0x21, 0x00, 0x00, 0xc0, 0x87, 0xf0, 0x11, 0x42, 0x08, 0x21, 0x84, 0x10, 0x42, 0x08, 0x21, 0x84,
    0x10, 0x42, 0x08, 0x21, 0x84, 0x10, 0x42, 0xc8, 0x60, 0x77, 0x3a, 0xcc, 0x75, 0xbe, 0xef, 0x6b,
    0x7f, 0x3f, 0x02, 0x91, 0x44, 0xa6, 0x50, 0x69, 0x74, 0x06, 0x93, 0xc5, 0xe6, 0x70, 0xf9, 0xbe,
    0x9f, 0x80, 0x40, 0x24, 0x91, 0x29, 0x54, 0x1a, 0x9d, 0xc1, 0x64, 0xb1, 0x39, 0xdc, 0xdf, 0x0b,
    0x82, 0x80, 0x40, 0x24, 0x91, 0x29, 0x54, 0x1a, 0x9d, 0xc1, 0x64, 0xb1, 0x39, 0xdc, 0xf0, 0x82,
    0x28, 0x20, 0x10, 0x49, 0x64, 0x0a, 0x95, 0x46, 0x67, 0x30, 0x59, 0x6c, 0x0e, 0x37, 0xbe, 0x20,
    0x09, 0x08, 0x44, 0x12, 0x99, 0x42, 0xa5, 0xd1, 0x19, 0x4c, 0x16, 0x9b, 0xc3, 0x4d, 0x2f, 0xc8,
    0x02, 0x02, 0x91, 0x44, 0xa6, 0x50, 0x69, 0x74, 0x06, 0x93, 0xc5, 0xe6, 0x70, 0xf3, 0x0b, 0x8a,
    0x80, 0x40, 0x24, 0x91, 0x29, 0x54, 0x1a, 0x9d, 0xc1, 0x64, 0xb1, 0x39, 0xdc, 0xf2, 0x82, 0x2a,
    0x20, 0x10, 0x49, 0x64, 0x0a, 0x95, 0x46, 0x67, 0x30, 0x59, 0x6c, 0x0e, 0xb7, 0xbe, 0xa0, 0x09,
    0x08, 0x44, 0x12, 0x99, 0x42, 0xa5, 0xd1, 0x19, 0x4c, 0x16, 0x9b, 0xc3, 0x6d, 0x2f, 0xe8, 0x02,
    0x02, 0x91, 0x44, 0xa6, 0x50, 0x69, 0x74, 0x06, 0x93, 0xc5, 0xe6, 0x70, 0xfb, 0x0b, 0x86, 0x80,
    0x40, 0x24, 0x91, 0x29, 0x54, 0x1a, 0x9d, 0xc1, 0x64, 0xb1, 0x39, 0xdc, 0xf1, 0x82, 0x29, 0x20,
    0x10, 0x49, 0x64, 0x0a, 0x95, 0x46, 0x67, 0x30, 0x59, 0x6c, 0x0e, 0x77, 0xbe, 0x60, 0x09, 0x08,
    0x44, 0x12, 0x99, 0x42, 0xa5, 0xd1, 0x19, 0x4c, 0x16, 0x9b, 0xc3, 0x5d, 0x2f, 0xd8, 0x02, 0x02,
    0x91, 0x44, 0xa6, 0x50, 0x69, 0x74, 0x06, 0x93, 0xc5, 0xe6, 0x70, 0xf7, 0x0b, 0x8e, 0x80, 0x40,
    0x24, 0x91, 0x29, 0x54, 0x1a, 0x9d, 0xc1, 0x64, 0xb1, 0x39, 0xdc, 0xf3, 0x82, 0x2b, 0x20, 0x10,
    0x49, 0x64, 0x0a, 0x95, 0x46, 0x67, 0x30, 0x59, 0x6c, 0x0e, 0x97, 0x7f, 0x4e, 0x4b, 0x6f, 0x1f,
    0x16, 0xf6, 0x15, 0x5b, 0x00, 0x00, 0x00, 0x00, 0x49, 0x45, 0x4e, 0x44, 0xae, 0x42, 0x60, 0x82};

constexpr int kFootR = 7, kChest = 2, kNeck = 3, kHead = 4, kThighR = 5, kUpperarmR = 9, kThighL = 24,
              kUpperarmL = 28;

struct Draft {
    std::string title = "Selftest";
    std::vector<Point> points;
    std::vector<Triangle> triangles;
    std::vector<uint8_t> picture{std::begin(kPicture), std::end(kPicture)};
};

void Push16(std::vector<uint8_t>& out, unsigned v) {
    out.push_back(static_cast<uint8_t>(v));
    out.push_back(static_cast<uint8_t>(v >> 8));
}

std::vector<uint8_t> Write(const Draft& draft) {
    std::vector<uint8_t> out{'M', 'V', 'S', 'K', 1, 0, 0, static_cast<uint8_t>(draft.title.size())};
    out.insert(out.end(), draft.title.begin(), draft.title.end());
    Push16(out, static_cast<unsigned>(draft.points.size()));
    Push16(out, static_cast<unsigned>(draft.triangles.size()));
    Push16(out, static_cast<unsigned>(draft.picture.size()));
    Push16(out, static_cast<unsigned>(draft.picture.size() >> 16));
    for (const Point& p : draft.points) {
        Push16(out, static_cast<uint16_t>(p.x));
        Push16(out, static_cast<uint16_t>(p.y));
        Push16(out, static_cast<uint16_t>(p.z));
        for (const uint8_t b : {static_cast<uint8_t>(p.nx), static_cast<uint8_t>(p.ny), static_cast<uint8_t>(p.nz),
                                p.boneA, p.boneB, p.weightA})
            out.push_back(b);
        Push16(out, p.u);
        Push16(out, p.v);
    }
    for (const Triangle& t : draft.triangles) {
        for (const uint16_t k : t) Push16(out, k);
    }
    out.insert(out.end(), draft.picture.begin(), draft.picture.end());
    return out;
}

Point MakePoint(int xUnits, int yUnits, int zUnits, int bone) {
    Point p;
    p.x = static_cast<int16_t>(xUnits);
    p.y = static_cast<int16_t>(yUnits);
    p.z = static_cast<int16_t>(zUnits);
    p.ny = 127;
    p.boneA = static_cast<uint8_t>(bone);
    p.weightA = 255;
    return p;
}

// A box of 24 points (flat normals) between `low` and `high` centimetres, all on `bone`; with `blendTop` the points at
// the top are shared with the neck.
void AddBox(Draft& draft, const int (&low)[3], const int (&high)[3], int bone, bool blendTop = false) {
    for (int face = 0; face < 6; ++face) {
        const int axis = face / 2;
        const bool far = face % 2 == 0;
        const int u = axis == 0 ? 1 : 0, v = axis == 2 ? 1 : 2;
        const auto base = static_cast<uint16_t>(draft.points.size());
        for (int corner = 0; corner < 4; ++corner) {
            const int i = corner == 1 || corner == 2 ? 1 : 0, j = corner >= 2 ? 1 : 0;
            int at[3];
            at[axis] = far ? high[axis] : low[axis];
            at[u] = i ? high[u] : low[u];
            at[v] = j ? high[v] : low[v];
            Point p = MakePoint(at[0] * kUnitsPerCm, at[1] * kUnitsPerCm, at[2] * kUnitsPerCm, bone);
            p.ny = 0;
            (axis == 0 ? p.nx : axis == 1 ? p.ny : p.nz) = static_cast<int8_t>(far ? 127 : -127);
            if (blendTop && at[2] == high[2]) {
                p.boneB = kNeck;
                p.weightA = 200;
            }
            p.u = static_cast<uint16_t>(i * 65535);
            p.v = static_cast<uint16_t>(j * 65535);
            draft.points.push_back(p);
        }
        const bool flip = (axis != 1) == far;
        for (const auto& t : {std::array<int, 3>{0, 1, 2}, std::array<int, 3>{0, 2, 3}}) {
            Triangle out{};
            for (int k = 0; k < 3; ++k) out[k] = static_cast<uint16_t>(base + t[flip ? 2 - k : k]);
            draft.triangles.push_back(out);
        }
    }
}

Draft Formula() {
    Draft d;
    AddBox(d, {-20, -10, 2}, {-2, 10, 90}, kThighR);
    AddBox(d, {2, -10, 2}, {20, 10, 90}, kThighL);
    AddBox(d, {-22, -12, 90}, {22, 12, 150}, kChest, true);
    AddBox(d, {-10, -10, 152}, {10, 10, 182}, kHead);
    AddBox(d, {-60, -5, 140}, {-23, 5, 150}, kUpperarmR);
    AddBox(d, {23, -5, 140}, {60, 5, 150}, kUpperarmL);
    return d;
}

int NearestBone(const Point& p) {
    int best = 0;
    double bestSquared = 1e30;
    for (int i = 0; i < kBoneCount; ++i) {
        const double dx = p.x / 64.0 - kBones[i].x, dy = p.y / 64.0 - kBones[i].y, dz = p.z / 64.0 - kBones[i].z;
        const double squared = dx * dx + dy * dy + dz * dz;
        if (squared < bestSquared) {
            bestSquared = squared;
            best = i;
        }
    }
    return best;
}

void OnNearestBones(Draft& draft) {
    for (Point& p : draft.points) p.boneA = static_cast<uint8_t>(NearestBone(p));
}

// ---- the bodies that are each refused by one rule of the shape ----

Draft NineTorsos() {
    Draft d;
    for (int i = 0; i < 9; ++i) AddBox(d, {-15, -10, 0}, {15, 10, 170}, kChest);
    return d;
}

Draft HungOnOneFoot() {
    Draft d;
    AddBox(d, {-15, -10, 20}, {15, 10, 125}, kFootR);
    return d;
}

// A torso with a board across it, 2.1 m wide and 1 m high, cut into 10 x 10.
Draft TorsoAndBoard() {
    Draft d;
    AddBox(d, {-15, -10, 0}, {15, 10, 170}, kChest);
    const auto base = static_cast<uint16_t>(d.points.size());
    for (int j = 0; j <= 10; ++j) {
        for (int i = 0; i <= 10; ++i)
            d.points.push_back(MakePoint((-105 + 21 * i) * 64, 0, (60 + 10 * j) * 64, kChest));
    }
    for (int j = 0; j < 10; ++j) {
        for (int i = 0; i < 10; ++i) {
            const auto a = static_cast<uint16_t>(base + j * 11 + i);
            d.triangles.push_back({a, static_cast<uint16_t>(a + 1), static_cast<uint16_t>(a + 12)});
            d.triangles.push_back({a, static_cast<uint16_t>(a + 12), static_cast<uint16_t>(a + 11)});
        }
    }
    OnNearestBones(d);
    return d;
}

Draft Needle() {
    Draft d;
    AddBox(d, {-1, -1, 20}, {1, 1, 150}, kChest);
    OnNearestBones(d);
    return d;
}

// ---- the package and pak of the good body ----

struct Reference {
    const char* file;
    size_t size;
    const char* sha256;
};
constexpr Reference kBuilt[] = {
    {"uasset", 2071, "3fca7a524b7014da7db9ff23dc2d8806cdbe11b9d268524f276194131139f684"},
    {"uexp", 9288, "33f13512a2d13f56fa125708a1b4a78a6285e94f578ef2d1eb5264525f5d4b64"},
    {"pak", 12126, "5183dde559173a1ded9bb7ed7ffd232fafd70a4bfa4ad327621c7513ba9364ae"},
};

bool Matches(const std::vector<uint8_t>& bytes, const Reference& want) {
    uint8_t digest[32];
    if (bytes.size() != want.size || !coop::net::Sha256(bytes.data(), bytes.size(), digest)) return false;
    std::string hex;
    for (const uint8_t b : digest) {
        hex.push_back("0123456789abcdef"[b >> 4]);
        hex.push_back("0123456789abcdef"[b & 0xF]);
    }
    return hex == want.sha256;
}

// The made-up skeleton: a root turned by a third about (1, 1, 1) and scaled 100, as the game's root is scaled, and the
// table's bones under it, the second under the first and the third under the second, with turns of their own. Each local
// place undoes the turns and the scale above it, so that the composed place is the table's.
ue_wrap::skeletal_mesh_package::SkeletonData TurnedSkeleton() {
    ue_wrap::skeletal_mesh_package::SkeletonData bones(1 + kBoneCount);
    bones[0].name = "root";
    bones[0].rotation = {0.5f, 0.5f, 0.5f, 0.5f};
    bones[0].scale = {100, 100, 100};
    for (int i = 0; i < kBoneCount; ++i) {
        ue_wrap::skeletal_mesh_package::Bone& bone = bones[1 + i];
        const bool chained = i == 1 || i == 2;
        bone.name = kBones[i].name;
        bone.parent = chained ? i : 0;   // the table's bone before it stands at i
        double x = kBones[i].x, y = kBones[i].y, z = kBones[i].z;
        if (chained) {
            x -= kBones[i - 1].x;
            y -= kBones[i - 1].y;
            z -= kBones[i - 1].z;
        }
        const std::array<double, 3> local = i == 1   ? std::array<double, 3>{-y, -z, x}
                                            : i == 2 ? std::array<double, 3>{-z, x, -y}
                                                     : std::array<double, 3>{y, z, x};
        for (int k = 0; k < 3; ++k) bone.place[k] = static_cast<float>(local[k] / 100);
    }
    bones[1].rotation = {0, 0, 1, 0};
    bones[2].rotation = {0.5f, 0.5f, 0.5f, 0.5f};
    return bones;
}

}  // namespace

bool RunSelftest() {
    static std::once_flag once;
    static bool verdict = false;
    std::call_once(once, [] {
        const auto began = std::chrono::steady_clock::now();
        int total = 0, pass = 0;
        std::string firstFail;
        const auto expect = [&](bool ok, const std::string& what) {
            ++total;
            if (ok) ++pass;
            else if (firstFail.empty()) firstFail = what;
        };
        Skin skin, good;
        const auto judged = [&](const std::vector<uint8_t>& file, Refusal want) {
            const Refusal got = Check(file.data(), file.size(), skin);
            expect(got == want, std::string("a file for ") + RefusalName(want) + " met " + RefusalName(got));
        };
        const auto spoiled = [&](Refusal want, auto&& spoil) {
            Draft d = Formula();
            spoil(d);
            judged(Write(d), want);
        };

        const std::vector<uint8_t> file = Write(Formula());
        const Refusal verdictOfGood = Check(file.data(), file.size(), good);
        expect(verdictOfGood == Refusal::None, std::string("the formula body met ") + RefusalName(verdictOfGood));

        judged({}, Refusal::Size);
        std::vector<uint8_t> bytes = file;
        bytes[3] = 'X';
        judged(bytes, Refusal::Head);
        bytes = file;
        bytes[4] = 2;
        judged(bytes, Refusal::Newer);
        spoiled(Refusal::Title, [](Draft& d) { d.title = " elftest"; });
        bytes = file;
        bytes.push_back(0);
        judged(bytes, Refusal::Counts);
        spoiled(Refusal::Index, [](Draft& d) { d.triangles[0][2] = static_cast<uint16_t>(d.points.size()); });
        spoiled(Refusal::Weight, [](Draft& d) { d.points[0].boneA = kBoneCount; });
        spoiled(Refusal::Normal, [](Draft& d) { d.points[0].nx = d.points[0].ny = d.points[0].nz = 0; });
        spoiled(Refusal::Place, [](Draft& d) { d.points[0].x = 134 * 64 + 1; });
        spoiled(Refusal::Reach, [](Draft& d) { d.points[0].z = 240 * 64; });
        judged(Write(NineTorsos()), Refusal::Surface);
        judged(Write(HungOnOneFoot()), Refusal::Lean);
        judged(Write(TorsoAndBoard()), Refusal::Wall);
        judged(Write(Needle()), Refusal::NoBody);
        spoiled(Refusal::Picture, [](Draft& d) { d.picture[1] = 'X'; });

        if (verdictOfGood == Refusal::None) {
            Built built;
            const char* wrong = BuildPak(good, TurnedSkeleton(), built);
            expect(wrong == nullptr, std::string("the build refused: ") + (wrong ? wrong : ""));
            const std::vector<uint8_t>* made[] = {&built.uasset, &built.uexp, &built.pak};
            for (size_t i = 0; i < std::size(kBuilt); ++i)
                expect(Matches(*made[i], kBuilt[i]), std::string("the built ") + kBuilt[i].file + " is not the reference");

            auto moved = TurnedSkeleton();
            moved[2].place[2] += 0.02f;   // 2 cm under the root's scale
            const char* changed = BuildPak(good, moved, built);
            expect(changed && std::string_view(changed) == "the game's body has changed",
                   "a skeleton with a moved bone was not refused");
        }

        verdict = firstFail.empty();
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - began).count();
        if (verdict) UE_LOGI("skin_file selftest: ALL PASS (%d checks) in %.2f ms", total, ms);
        else UE_LOGE("skin_file selftest FAIL: %s (%d of %d passed) in %.2f ms", firstFail.c_str(), pass, total, ms);
    });
    return verdict;
}

}  // namespace coop::skin_file
