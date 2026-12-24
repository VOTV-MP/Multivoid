// coop/printer_model/model_selftest.cpp -- see coop/printer_model/model_selftest.h. The names, the obj, the mtl and the cfg;
// the pictures and the model file are model_selftest_file.cpp.

#include "coop/printer_model/model_selftest.h"

#include "model_selftest_detail.h"

#include "coop/printer_model/model_cfg.h"
#include "coop/printer_model/model_names.h"
#include "coop/printer_model/model_text.h"

#include <chrono>
#include <mutex>
#include <string>

namespace coop::printer_model {
namespace {

using selftest::Checker;

// ---- names ------------------------------------------------------------------------------------------------------------

void NameRows(Checker& check) {
    constexpr Refusal kOk = Refusal::None, kBad = Refusal::BadName;
    check.Is(CheckTextureName(""), kOk, "a texture name may be empty, as the game's first section is");
    check.Is(CheckTextureName("my model"), kOk, "the model's name is a texture name");
    check.Is(CheckTextureName("mAmB"), kOk, "the accumulated material names are a texture name");
    check.Is(CheckTextureName(std::string(200, 'a')), kOk, "a texture name of 200 bytes");
    check.Is(CheckTextureName(std::string(201, 'a')), kBad, "a texture name of 201 bytes");
    check.Is(CheckName("Material.001"), kOk, "a dot stays legal");
    check.Is(CheckName(std::string(60, 'a')), kOk, "a name of 60 bytes");
    check.Is(CheckName(std::string(61, 'a')), kBad, "a name of 61 bytes");
    check.Is(CheckName(""), kBad, "an empty name is not one");
    check.Is(CheckName("a\\b"), kBad, "a back slash");
    check.Is(CheckName("a..b"), kBad, "two dots");
    check.Is(CheckName("a\tb"), kBad, "a control character");
    check.Is(CheckName("a\xC2\x85"), kBad, "a C1 control");
    check.Is(CheckName("a\xE2\x80\xAE" "b"), kBad, "a right-to-left override");
    check.Is(CheckName("a\xEF\xBC\x8F" "b"), kBad, "a fullwidth solidus");
    check.Is(CheckName("a\xC0\xAF"), kBad, "ill-formed UTF-8");

    check.Is(CheckModelName("my model"), kOk, "a model name with a space");
    check.Is(CheckModelName("\xD0\xBC\xD0\xBE\xD0\xB4"), kOk, "a Cyrillic model name");
    check.Is(CheckModelName("console"), kOk, "a name that only begins as a device's does");
    check.Is(CheckModelName("COM10"), kOk, "COM10 is no device");
    check.Is(CheckModelName("CON"), kBad, "a device-name model");
    check.Is(CheckModelName("aux.obj"), kBad, "a device name before a dot");
    check.Is(CheckModelName("nul .x"), kBad, "a device name before a space and a dot");
    check.Is(CheckModelName("Com0"), kBad, "COM0");
    check.Is(CheckModelName("lpt\xC2\xB9"), kBad, "LPT and a superscript one");
    check.Is(CheckModelName("conout$"), kBad, "CONOUT$");
    check.Is(CheckModelName("a."), kBad, "a trailing dot");
    check.Is(CheckModelName("a "), kBad, "a trailing space");
    check.Is(CheckModelName(".."), kBad, "the parent folder");
    check.Is(CheckModelName("a/b"), kBad, "a path");
    check.Is(CheckModelName(std::string(96, 'a')), kBad, "a model name of 96 bytes");
    check(FoldName("WALL\xD0\x90") == FoldName("wall\xD0\xB0"), "names fold their case past ASCII");
}

// ---- the obj ----------------------------------------------------------------------------------------------------------

Refusal Obj(const std::string& raw, bool keepMtllib = false) {
    ObjText out;
    return ReadObj(raw, keepMtllib, out);
}

const char* const kThree = "v 0 0 0\nv 1 0 0\nv 0 1 0\n";

// One face of `corners` corners, all the first three vertices.
std::string Fan(uint32_t corners) {
    std::string f = "f";
    for (uint32_t i = 0; i < corners; ++i) f += i % 3 == 0 ? " 1" : i % 3 == 1 ? " 2" : " 3";
    return f + "\n";
}

// `count` usemtl lines, one face after each, over `names` names in turn.
std::string Materials(int count, int names) {
    std::string s = kThree;
    for (int i = 0; i < count; ++i) s += "usemtl m" + std::to_string(i % names) + "\nf 1 2 3\n";
    return s;
}

// `count` o lines, one face after each.
std::string Parts(int count, bool oneName) {
    std::string s = kThree;
    for (int i = 0; i < count; ++i) s += "o p" + (oneName ? std::string() : std::to_string(i)) + "\nf 1 2 3\n";
    return s;
}

void ObjRows(Checker& check) {
    const std::string cube =
        "\xEF\xBB\xBF# comment\nmtllib a b.mtl\no box\r\n  v 0 0 0 1\nv +10 0 -0\nv 10 10 5e-1\nv 0 10 0\nvt 0 0 0\n"
        "vn 0 0 1\nusemtl mA \nf -4/1/1 -3/-1/-1 -2//1 4\nl 1 2\ns off\nmtllib other.mtl\n";
    const std::string canonical =
        "mtllib m.mtl\no box\nv 0 0 0\nv 10 0 -0\nv 10 10 0.5\nv 0 10 0\nvt 0 0\nvn 0 0 1\nusemtl mA\n"
        "f 1/1/1 2/1/1 3//1 4\ns off\n";
    ObjText out;
    check.Is(ReadObj(cube, true, out), Refusal::None, "an obj with negative indices reads");
    check(out.text == canonical && out.sawMtllib && out.triangles == 2 && out.parts == 1,
          "the canonical text: positive indices, extra values and other lines gone, the first mtllib renamed");
    ObjText again;
    check(ReadObj(out.text, true, again) == Refusal::None && again.text == out.text, "a canonical obj reads as itself");
    check(ReadObj(cube, false, again) == Refusal::None && again.text == canonical.substr(13),
          "with no mtl in the folder the mtllib line is gone");
    check(FirstMtllib(cube) == "a b.mtl", "the first mtllib names its file, spaces and all");
    check.Is(Obj(std::string(kThree) + "o\ng\nusemtl\nf 1 2 3\n"), Refusal::None, "empty o, g and usemtl names are kept");

    const std::string three = kThree;
    check.Is(Obj(three + "f 1 2\n"), Refusal::ShortFace, "a face of 2 corners");
    check.Is(Obj("v nan 0 0\n"), Refusal::BadNumber, "a NaN");
    check.Is(Obj("v 1e39 0 0\n"), Refusal::BadNumber, "1e39 is past a float");
    check.Is(Obj("vt 0 inf\n"), Refusal::BadNumber, "an infinity");
    check.Is(Obj("v 1,5 0 0\n"), Refusal::BadNumber, "a comma for a point");
    check.Is(Obj("v 1000 -1000 0\nv 0 0 0\nv 0 1 0\nf 1 2 3\n"), Refusal::None, "a coordinate at 1000 cm");
    check.Is(Obj("v 1001 0 0\n"), Refusal::OutOfRange, "a coordinate past 1000 cm");
    check.Is(Obj("v 1 2\n"), Refusal::BadLine, "a vertex of two values");
    check.Is(Obj("s x\n"), Refusal::BadLine, "a smoothing group that is no number");
    check.Is(Obj(three + "f 1 2 4\n"), Refusal::BadIndex, "an index past the vertices read");
    check.Is(Obj(three + "f 0 1 2\n"), Refusal::BadIndex, "an index of 0");
    check.Is(Obj(three + "f -4 1 2\n"), Refusal::BadIndex, "a negative index past the first vertex");
    check.Is(Obj(three + "f 1/1 2 3\n"), Refusal::BadIndex, "a uv index with no uv");
    check.Is(Obj("usemtl \\..\\x\n"), Refusal::BadName, "a usemtl that climbs out of its folder");
    check.Is(Obj("g " + std::string(61, 'a') + "\n"), Refusal::BadName, "a g name of 61 bytes");
    check.Is(Obj("#" + std::string(kObjMaxLineBytes, 'a') + "\n"), Refusal::LineTooLong, "a line over 64 KiB");
    check.Is(Obj(std::string(kObjMaxBytes + 1, '\n')), Refusal::TooLarge, "an obj over 32 MiB");

    check(ReadObj(Materials(64, 64), false, out) == Refusal::None && out.parts == 64, "64 materials");
    check.Is(Obj(Materials(65, 65)), Refusal::TooManyParts, "65 materials");
    check(ReadObj(Materials(64, 2), false, out) == Refusal::None && out.parts == 64, "two materials in turn, 64 times");
    check.Is(Obj(Materials(65, 2)), Refusal::TooManyParts, "two materials in turn, 65 times");
    check.Is(Obj(Materials(65, 1)), Refusal::TooManyParts, "one material named 65 times");
    std::string groups;
    for (uint32_t i = 0; i <= kObjMaxGroupLines; ++i) groups += "usemtl m\n";
    check.Is(Obj(groups), Refusal::TooManyGroupLines, "4097 usemtl lines");

    const std::string hull = three + "o UCX_a\n";
    const std::string body = "o body\nf 1 2 3\n";  // the visible face every taken model has
    check(ReadObj(hull + Fan(514) + body, false, out) == Refusal::None && out.hulls == 1,
          "a UCX_ object of 512 triangles");
    check.Is(Obj(hull + Fan(515)), Refusal::HullTriangles, "a UCX_ object of 513 triangles");
    check.Is(Obj(hull + Fan(300) + "g part\n" + Fan(300)), Refusal::HullTriangles,
             "a g line inside a UCX_ object does not end it");
    std::string wide, face = "f";
    for (int i = 1; i <= 257; ++i) wide += "v 0 0 0\n", face += " " + std::to_string(i);
    check.Is(Obj(wide + "o UCX_a\n" + face + "\n"), Refusal::HullVertices, "a UCX_ object of 257 vertices");
    std::string hulls;
    for (uint32_t i = 0; i <= kObjMaxHulls; ++i) hulls += "o UCX_" + std::to_string(i) + "\n";
    check.Is(Obj(hulls), Refusal::TooManyHulls, "17 UCX_ objects");
    std::string same = kThree;
    for (uint32_t i = 0; i < kObjMaxHulls; ++i) same += "o UCX_a\nf 1 2 3\n";
    check.Is(Obj(same + body), Refusal::None, "16 o lines of one UCX_ name with faces");
    check.Is(Obj(same + "o UCX_a\nf 1 2 3\n"), Refusal::TooManyHulls, "17 o lines of one UCX_ name with faces");

    check.Is(Obj(Parts(64, false)), Refusal::None, "64 o lines with faces");
    check.Is(Obj(Parts(65, false)), Refusal::TooManyParts, "65 o lines with faces");
    check.Is(Obj(Parts(65, true)), Refusal::TooManyParts, "65 o lines of one repeated name");
    check.Is(Obj(Parts(64, false) + "g q\nf 1 2 3\n"), Refusal::TooManyParts, "a g line with a face counts too");
    check.Is(Obj(Parts(64, false) + "o bare\no UCX_a\nf 1 2 3\ng in\nf 1 2 3\n"), Refusal::None,
             "neither a line with no face nor one of a UCX_ object counts");

    std::string materials = kThree;
    for (int i = 0; i < 65; ++i) materials += "usemtl UCX_" + std::to_string(i) + "\nf 1 2 3\n";
    check.Is(Obj(materials), Refusal::TooManyParts, "65 usemtl names that start UCX_");
    std::string idle = kThree;
    for (int i = 0; i < 100; ++i) idle += "usemtl m" + std::to_string(i) + "\n";
    check(ReadObj(idle + "f 1 2 3\n", false, out) == Refusal::None && out.parts == 1, "a usemtl with no face is no part");
    check(ReadObj(three + "g UCX_box\nf 1 2 3\no body\n" + Fan(515), false, out) == Refusal::None && out.hulls == 1,
          "an o line ends the g name before it");
    check(ReadObj(three + Fan(kObjMaxFaceCorners), false, out) == Refusal::None &&
              ReadObj(out.text, false, again) == Refusal::None && again.text == out.text,
          "a face of 1024 corners reads back");
    check.Is(Obj(three + Fan(kObjMaxFaceCorners + 1)), Refusal::TooManyCorners, "a face of 1025 corners");
    check.Is(Obj(""), Refusal::NoVisibleFace, "an empty obj");
    check.Is(Obj(hull + "f 1 2 3\n"), Refusal::NoVisibleFace, "faces of a UCX_ object alone");

    std::string many = kThree;
    for (int i = 0; i < 200; ++i) many += Fan(1002);
    check(ReadObj(many, false, out) == Refusal::None && out.triangles == kObjMaxTriangles, "200,000 triangles");
    check.Is(Obj(many + "f 1 2 3\n"), Refusal::TooManyTriangles, "200,001 triangles");
    std::string uvs;
    for (uint32_t i = 0; i <= kObjMaxAttributes; ++i) uvs += "vt 0 0\n";
    check.Is(Obj(uvs), Refusal::TooManyVertices, "400,001 vt lines");
}

// ---- the mtl and the cfg ----------------------------------------------------------------------------------------------

void MtlRows(Checker& check) {
    const std::string blender =
        "# Blender 4.1 MTL File: 'None'\n# www.blender.org\n\nnewmtl Material.001\nNs 250.000000\nKa 1.000000 1.000000 1.000000\n"
        "Kd 0.800000 0.800000 0.800000\nKs 0.500000 0.500000 0.500000\nKe 0.000000 0.000000 0.000000\nNi 1.450000\n"
        "d 1.000000\nillum 2\nmap_Kd C:\\textures\\a.png\n";
    std::string out, again;
    check(ReadMtl(blender, out) == Refusal::None && out == "newmtl Material.001\nKd 0.8 0.8 0.8\n",
          "an ordinary Blender mtl keeps newmtl and Kd");
    check(ReadMtl(out, again) == Refusal::None && again == out, "a canonical mtl reads as itself");
    std::string many;
    for (uint32_t i = 0; i <= kMtlMaxMaterials; ++i) many += "newmtl m" + std::to_string(i) + "\n";
    check.Is(ReadMtl(many, out), Refusal::TooManyMaterials, "33 materials");
    check.Is(ReadMtl("newmtl a\\b\n", out), Refusal::BadName, "a material name with a back slash");
    check.Is(ReadMtl("newmtl a\nKd nan 0 0\n", out), Refusal::BadNumber, "a Kd of NaN");
    check.Is(ReadMtl(std::string(kMtlMaxBytes + 1, '\n'), out), Refusal::TooLarge, "an mtl over 64 KiB");
}

// properties.cfg as the game writes it for the sections '', '' and 'mAmB': ui_printer's prepareCfg.
std::string GameCfg() {
    std::string s;
    for (const char* const section : {"", "", "mAmB"})
        for (const char* const type : {"diffuse_", "pbr_", "normal_", "emissive_"})
            s += std::string("filter_") + type + section + "=0\n";
    return s + "physical_material=0\nemissive_strength=0\nis_lamp=0\nlamp_color=(R=1,G=1,B=1)\nlamp_offset=(X=0,Y=0,Z=0)\n"
               "lamp_intensity=5000\nlamp_attenuation=2500\nlamp_shadows=0\nhealth=0\nimpact_resistance=0\n"
               "damage_resistance=0\nlight_toggle=0";
}

const char* const kGameCfgCanonical =
    "physical_material=0\nemissive_strength=0\nis_lamp=0\nlamp_color=(R=1,G=1,B=1)\nlamp_offset=(X=0,Y=0,Z=0)\n"
    "lamp_intensity=5000\nlamp_attenuation=2500\nlamp_shadows=0\nhealth=0\nimpact_resistance=0\ndamage_resistance=0\n"
    "light_toggle=0\nfilter_diffuse_=0\nfilter_diffuse_mAmB=0\nfilter_pbr_=0\nfilter_pbr_mAmB=0\nfilter_normal_=0\n"
    "filter_normal_mAmB=0\nfilter_emissive_=0\nfilter_emissive_mAmB=0\n";

void CfgRows(Checker& check) {
    std::string out, again;
    const std::string game = GameCfg();
    check(ReadCfg(game, out) == Refusal::None && out == kGameCfgCanonical, "a cfg the game wrote, its doubled keys once");
    check(ReadCfg(out, again) == Refusal::None && again == out, "a canonical cfg reads as itself");
    std::string wide = "\xFF\xFE";
    for (const char c : game) wide += c, wide += '\0';
    check(ReadCfg(wide, again) == Refusal::None && again == out, "the same cfg saved as UTF-16");

    check(ReadCfg("filter_diffuse_a=0\nfilter_diffuse_b=1\nfilter_diffuse_A=1\nis_lamp=1\nIS_LAMP=0\n", out) == Refusal::None &&
              out == "is_lamp=0\nfilter_diffuse_A=1\nfilter_diffuse_b=1\n",
          "a doubled key: the last wins, without case");
    check(ReadCfg("emissive_strength=500\nlamp_intensity=-3\nphysical_material=99\nlamp_offset=(X=-5000,Y=2,Z=0)\n"
                  "lamp_color=(R=2,G=0.5,B=-1,A=1)\nlamp_attenuation=1e9\nhealth=2.5\n", out) == Refusal::None &&
              out == "physical_material=15\nemissive_strength=100\nlamp_color=(R=1,G=0.5,B=0,A=1)\n"
                     "lamp_offset=(X=-1000,Y=2,Z=0)\nlamp_intensity=0\nlamp_attenuation=20000\nhealth=2.5\n",
          "every number is clamped to its range");
    check(ReadCfg("explotano=5\nfoo=1\nno equals\nfilter_bump_a=1\nfilter_diffuse_..\\x=1\nhealth=5\n", out) == Refusal::None &&
              out == "health=5\n",
          "explotano and unknown lines are dropped");
    check(ReadCfg("filter_diffuse_a=b=0\nhealth=5\n", out) == Refusal::None && out == "health=5\n",
          "a filter line with a second = is dropped");
    check.Is(ReadCfg("health=nan\n", out), Refusal::BadNumber, "a health of NaN");
    check.Is(ReadCfg("lamp_intensity=\n", out), Refusal::BadNumber, "a key with no number");
    check.Is(ReadCfg("lamp_color=(R=1,G=1)\n", out), Refusal::BadLine, "a colour with no blue");
    std::string lines;
    for (int i = 0; i < 100000; ++i) lines += "is_lamp=1\n";
    check.Is(ReadCfg(lines, out), Refusal::TooLarge, "a cfg of 100,000 lines");
    std::string filters;
    for (uint32_t i = 0; i <= kCfgMaxFilters; ++i) filters += "filter_diffuse_" + std::to_string(i) + "=1\n";
    check.Is(ReadCfg(filters, out), Refusal::TooManyFilters, "161 texture filters");
}

bool Body() {
    const auto began = std::chrono::steady_clock::now();
    Checker check;
    NameRows(check);
    ObjRows(check);
    MtlRows(check);
    CfgRows(check);
    selftest::PictureRows(check);
    selftest::FileRows(check);
    selftest::CrossingRows(check);
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - began).count();
    if (check.pass == check.total) {
        UE_LOGI("printer_model selftest: ALL PASS (%d checks, %lld ms)", check.total, static_cast<long long>(ms));
        return true;
    }
    UE_LOGE("printer_model selftest FAIL: %d of %d checks passed", check.pass, check.total);
    return false;
}

}  // namespace

bool RunSelftest() {
    static std::once_flag ran;
    static bool verdict = false;
    std::call_once(ran, [] { verdict = Body(); });
    return verdict;
}

}  // namespace coop::printer_model
