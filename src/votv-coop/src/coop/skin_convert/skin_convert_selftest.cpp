// coop/skin_convert/skin_convert_selftest.cpp -- the boot selftest of the model converter (RunSelftest in
// skin_convert.h says what it holds). No file is read.

#include "coop/skin_convert/skin_convert.h"

#include "coop/skin_convert/formula_model.h"
#include "coop/object_content/formats/png_decode.h"
#include "coop/skin_file/skin_file.h"
#include "ue_wrap/core/log.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstring>
#include <mutex>
#include <string>

namespace coop::skin_convert {

namespace {

namespace png = coop::object_content::formats::png_decode;

constexpr int kForearmR = 10, kForearmL = 29;

// The middle of the forearm's points that lie nearest the body, against the player's elbow, in centimetres.
double ElbowOff(const coop::skin_file::Skin& skin, int bone) {
    const int inward = bone == kForearmL ? 1 : -1;
    int nearest = 1 << 30;
    for (const auto& p : skin.points) {
        if (p.boneA == bone) nearest = std::min(nearest, inward * p.x);
    }
    double sum[3] = {};
    int count = 0;
    for (const auto& p : skin.points) {
        if (p.boneA != bone || inward * p.x > nearest + 2) continue;
        sum[0] += p.x;
        sum[1] += p.y;
        sum[2] += p.z;
        ++count;
    }
    if (count == 0) return 1e9;
    const coop::skin_file::BoneRow& row = coop::skin_file::kBones[bone];
    const double unit = coop::skin_file::kUnitsPerCm;
    const double dx = sum[0] / count / unit - row.x, dy = sum[1] / count / unit - row.y,
                 dz = sum[2] / count / unit - row.z;
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

// Over every triangle: none has its corners running with its points' normals, which the engine would draw from inside.
bool FacesOutward(const coop::skin_file::Skin& skin) {
    for (const auto& t : skin.triangles) {
        const auto &a = skin.points[t[0]], &b = skin.points[t[1]], &c = skin.points[t[2]];
        const double ex = b.x - a.x, ey = b.y - a.y, ez = b.z - a.z, fx = c.x - a.x, fy = c.y - a.y, fz = c.z - a.z;
        const double with = (ey * fz - ez * fy) * (a.nx + b.nx + c.nx) + (ez * fx - ex * fz) * (a.ny + b.ny + c.ny) +
                            (ex * fy - ey * fx) * (a.nz + b.nz + c.nz);
        if (!(with < 0)) return false;
    }
    return !skin.triangles.empty();
}

// A texel in the middle of the formula picture's hole, which lies at (2, 2) on the atlas inside its border. The palette
// has red + green = 255 throughout and the hole's own entry has all the red, so a filled hole keeps the sum, not that red.
bool HoleFilled(const coop::skin_file::Skin& skin) {
    png::Image image;
    if (png::Decode(skin.picture.data(), skin.picture.size(), image) != png::Refusal::None) return false;
    constexpr int at = 2 + 11;
    if (image.width <= at || image.height <= at) return false;
    const uint8_t* const texel = &image.rgba[(static_cast<size_t>(at) * image.width + at) * 4];
    return texel[0] < 200 && texel[0] + texel[1] >= 254 && texel[0] + texel[1] <= 256;
}

// `from` written over with `to`, of the same length, wherever it stands in `bytes`.
void Rename(std::vector<uint8_t>& bytes, const char* from, const char* to) {
    const size_t length = std::strlen(from);
    for (size_t i = 0; i + length <= bytes.size(); ++i) {
        if (std::memcmp(&bytes[i], from, length) == 0) std::memcpy(&bytes[i], to, length);
    }
}

// How far the lowest point of the file lies from the floor, centimetres.
double LowestOff(const std::vector<uint8_t>& file) {
    coop::skin_file::Skin skin;
    if (coop::skin_file::Check(file.data(), file.size(), skin) != coop::skin_file::Refusal::None) return 1e9;
    int low = 1 << 30;
    for (const auto& p : skin.points) low = std::min<int>(low, p.z);
    return std::fabs(static_cast<double>(low) / coop::skin_file::kUnitsPerCm);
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
        Options options;
        options.title = "Selftest";

        const FormulaModel good = MakeFormulaModel(false);
        Result made;
        const Refusal why = Convert(good.model.data(), good.model.size(), nullptr, 0, options, made);
        expect(why == Refusal::None, std::string("the formula model met ") + RefusalWord(why, made.check));
        coop::skin_file::Skin skin;
        const auto judged = coop::skin_file::Check(made.file.data(), made.file.size(), skin);
        expect(judged == coop::skin_file::Refusal::None,
               std::string("the made file met ") + coop::skin_file::RefusalName(judged));
        expect(ElbowOff(skin, kForearmL) < 0.1 && ElbowOff(skin, kForearmR) < 0.1,
               "an elbow is not on the player's elbow");
        expect(FacesOutward(skin), "a face of the made file looks inward");
        expect(HoleFilled(skin), "the picture's hole is not filled");

        const FormulaModel split = MakeFormulaModel(true);
        Result apart;
        const Refusal whyApart = Convert(split.model.data(), split.model.size(), split.textures.data(),
                                         split.textures.size(), options, apart);
        expect(whyApart == Refusal::None && apart.file == made.file, "the split model does not make the same file");

        // Whose bytes a refusal is of: the model's beside good pictures, or the pictures' file's.
        std::vector<uint8_t> badModel = split.model;
        badModel[split.firstCornerPoint + 1] = 0x7F;
        Result ofModel;
        const Refusal whyModel = Convert(badModel.data(), badModel.size(), split.textures.data(), split.textures.size(),
                                         options, ofModel);
        expect(whyModel == Refusal::Broken && !ofModel.ofTextures, "a broken model is laid on its pictures' file");
        std::vector<uint8_t> badPictures = split.textures;
        badPictures[0] = 'X';
        Result ofPictures;
        const Refusal whyPictures = Convert(split.model.data(), split.model.size(), badPictures.data(),
                                            badPictures.size(), options, ofPictures);
        expect(whyPictures == Refusal::Head && ofPictures.ofTextures, "a broken pictures' file is not named");

        // Left and right named the other way round: the sides are told by where the joints lie.
        std::vector<uint8_t> mirrored = good.model;
        Rename(mirrored, "Bip01 L ", "Bip01 X ");
        Rename(mirrored, "Bip01 R ", "Bip01 L ");
        Rename(mirrored, "Bip01 X ", "Bip01 R ");
        Result swapped;
        const Refusal whySwapped = Convert(mirrored.data(), mirrored.size(), nullptr, 0, options, swapped);
        expect(whySwapped == Refusal::None && swapped.file == made.file,
               "names of exchanged sides do not make the same file");

        std::vector<uint8_t> footless = good.model;
        Rename(footless, "Foot", "Zzzz");
        Result peg;
        const Refusal whyPeg = Convert(footless.data(), footless.size(), nullptr, 0, options, peg);
        expect(whyPeg == Refusal::None && LowestOff(peg.file) < 0.2, "a model without feet does not stand on the floor");

        const std::atomic<bool> stop{true};
        Options stopped = options;
        stopped.cancel = &stop;
        Result none;
        expect(Convert(good.model.data(), good.model.size(), nullptr, 0, stopped, none) == Refusal::Cancelled &&
                   none.file.empty(),
               "a cancelled conversion does not say Cancelled");

        // One byte each: where, the byte put there, and the word.
        struct Break {
            size_t at;
            uint8_t byte;
            Refusal want;
        };
        const Break breaks[] = {
            {0, 'X', Refusal::Head},                          // the magic
            {4, 9, Refusal::Head},                            // the version
            {140, 0, Refusal::Broken},                        // no bones
            {good.boneOneParent, 5, Refusal::Shape},          // a parent after its child
            {good.boneTwoPlaceTop, 0x7F, Refusal::Shape},     // a number out of all bounds
            {204, 0, Refusal::Broken},                        // no bodyparts
            {good.pictureWidth, 0, Refusal::Broken},          // a picture of no width
            {good.firstCornerPoint + 1, 0x7F, Refusal::Broken},   // a corner past the points
            {good.thighLetter, 'X', Refusal::NoThigh},
            {good.spineLetter, 'X', Refusal::NoSpine},
        };
        for (const Break& b : breaks) {
            std::vector<uint8_t> bytes = good.model;
            bytes[b.at] = b.byte;
            Result out;
            const Refusal got = Convert(bytes.data(), bytes.size(), nullptr, 0, options, out);
            expect(got == b.want && out.file.empty(), std::string("a model broken for ") +
                                                          RefusalWord(b.want, out.check) + " met " +
                                                          RefusalWord(got, out.check));
        }

        verdict = firstFail.empty();
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - began).count();
        if (verdict) UE_LOGI("skin_convert selftest: ALL PASS (%d checks) in %.2f ms", total, ms);
        else UE_LOGE("skin_convert selftest FAIL: %s (%d of %d passed) in %.2f ms", firstFail.c_str(), pass, total, ms);
    });
    return verdict;
}

}  // namespace coop::skin_convert
