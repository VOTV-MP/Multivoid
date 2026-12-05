// coop/dev/custompic_measure_rawtex.cpp -- the custom-picture measure drill's raw-texture search: does any reflected UFunction
// make a UTexture2D from RAW pixels, so a client could skip LowEntry's PNG decode?
//
// Every loaded class whose name says it is a function library (Library, Helper) and the texture classes themselves are read
// through the engine's class list; each class's own UFunctions are listed, and a function whose name mentions a texture, an
// image, pixels or a bitmap is described by its parameters' property classes (read from the function's own property chain).
// An INPUT is a parameter with neither the out nor the return flag, or one that is `const` (a const array passed by
// reference carries the out flag too); an OUTPUT is a return value or a non-const out parameter. A CANDIDATE takes an array
// in, makes an object, and names a width and a height among its parameters. Near misses (an array in, an object out, no
// width and height: the compressed-bytes importers) are lines of their own, so a reader can see what was looked at. A
// candidate's timing is the raw leg's (custompic_measure_raw.cpp), by a hand-written call of LowEntry's PixelsToTexture2D;
// this file says it skipped only when that leg never ran.

#include "custompic_measure_detail.h"

#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <string>
#include <vector>

namespace coop::dev::custompic_measure::detail {
namespace {

namespace R = ue_wrap::reflection;
namespace OI = ue_wrap::object_index;

constexpr uint64_t kCpfConstParm = 0x2, kCpfOutParm = 0x100, kCpfReturnParm = 0x400;
constexpr int kMaxNearMisses = 40;
constexpr int kMaxCandidates = 12;

std::string Narrow(const std::wstring& w) {
    std::string out;
    for (const wchar_t c : w) out += c < 128 ? static_cast<char>(c) : '?';
    return out;
}

std::string Lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

bool Has(const std::string& lower, const char* part) { return lower.find(part) != std::string::npos; }

struct Sig {
    std::string text;       // name:Type, comma separated; outputs in brackets
    bool arrayIn = false;
    bool objectOut = false;
    bool width = false, height = false;
};

Sig Describe(void* fn) {
    Sig s;
    for (const R::ParamInfo& p : R::FunctionParams(fn)) {
        int32_t off = -1;
        std::wstring type;
        R::PropertyOffsetAndClass(fn, p.name.c_str(), off, type);
        if (type.size() > 8 && type.compare(type.size() - 8, 8, L"Property") == 0) type.resize(type.size() - 8);
        const bool output = (p.flags & kCpfReturnParm) || ((p.flags & kCpfOutParm) && !(p.flags & kCpfConstParm));
        const std::string name = Narrow(p.name), kind = type.empty() ? "?" : Narrow(type);
        if (!s.text.empty()) s.text += ", ";
        s.text += (output ? "[" : "") + name + ":" + kind + (output ? "]" : "");
        if (kind == "Array" && !output) s.arrayIn = true;
        if (kind == "Object" && output) s.objectOut = true;
        const std::string ln = Lower(name);
        if (Has(ln, "width") || ln == "sizex") s.width = true;
        if (Has(ln, "height") || ln == "sizey") s.height = true;
    }
    return s;
}

bool Wanted(const std::string& className) {
    return Has(className, "Library") || Has(className, "Helper") || className == "Texture2D" || className == "Texture" ||
           className == "Texture2DDynamic";
}

}  // namespace

void ReportRawTexture() {
    size_t classes = 0, functions = 0;
    int cands = 0, misses = 0;
    std::string first;
    const size_t n = OI::ClassLogSize();
    for (size_t pos = 0; pos < n; ++pos) {
        bool loaded = false;
        void* const cls = OI::ClassLogAt(pos, &loaded);
        if (!cls || !loaded) continue;
        const std::string cname = Narrow(R::ToString(R::NameOf(cls)));
        if (!Wanted(cname)) continue;
        ++classes;
        for (void* const fn : R::FunctionsOf(cls)) {
            ++functions;
            const std::string fname = Narrow(R::ToString(R::NameOf(fn)));
            const std::string ln = Lower(fname);
            if (!Has(ln, "texture") && !Has(ln, "image") && !Has(ln, "pixel") && !Has(ln, "bitmap")) continue;
            const Sig sig = Describe(fn);
            if (!sig.arrayIn || !sig.objectOut) continue;
            const std::string line = cname + "::" + fname + "(" + sig.text + ")";
            if (sig.width && sig.height) {
                if (first.empty()) first = line;
                if (cands++ < kMaxCandidates) {
                    char key[40];
                    std::snprintf(key, sizeof(key), "cp.rawtex.cand%d", cands - 1);
                    Fact(key, "%s", line.c_str());
                }
            } else if (misses++ < kMaxNearMisses) {
                Note("rawtex near miss (an array in, an object out, no width and height): %s", line.c_str());
            }
        }
    }
    if (!first.empty()) Fact("cp.rawtex", "%s (%d candidate(s))", first.c_str(), cands);
    else Fact("cp.rawtex", "none (%zu functions read on %zu library and texture classes; %d near miss(es) are the Notes above)", functions, classes, misses);
    // The timings are the raw leg's (custompic_measure_raw.cpp), said when the first stable source reached its 1024 px step.
    if (!RawTexMeasured()) {
        const char* const why = first.empty() ? "no raw-texture function exists" : "no stable source reached the 1024 px raw leg";
        Skipped("cp.rawtex.ms_inflate", why);
        Skipped("cp.rawtex.ms_rawtex", why);
        Skipped("cp.rawtex.dims", why);
    }
}

}  // namespace coop::dev::custompic_measure::detail
