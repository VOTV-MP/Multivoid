// coop/skin_convert/convert.cpp -- see coop/skin_convert/skin_convert.h: the order of a conversion and its notes. The
// model is read, its bones named, the whole fitted, the pictures laid on one, the file written, and the skin file's
// check run over it.

#include "coop/skin_convert/skin_convert.h"

#include "mdl_read.h"
#include "mdl_roles.h"
#include "skin_atlas.h"
#include "skin_fit.h"
#include "skin_texture.h"
#include "skin_write.h"

#include "coop/skin_file/skin_file.h"
#include "coop/text/name_filter.h"
#include "coop/text/utf8_codec.h"

#include <algorithm>
#include <iterator>
#include <new>

namespace coop::skin_convert {

namespace {

constexpr size_t kTitleRead = 1024;   // of the caller's title; the rest is cut before the cleaning
constexpr const char* kNoTitle = "model";

// The name filter's own answer of `raw`, with no space at either end and at most kTitleBytes; empty when nothing is left.
std::string Cleaned(const std::string& raw) {
    size_t read = std::min(raw.size(), kTitleRead);
    while (read > 0 && read < raw.size() && (static_cast<uint8_t>(raw[read]) & 0xC0) == 0x80) --read;   // a codepoint whole
    std::wstring wide;
    if (!coop::text::FromUtf8Strict(raw.data(), read, &wide)) return {};
    for (;;) {
        std::wstring next = coop::text::FilterNameChars(wide);
        while (!next.empty() && coop::text::IsSpaceSeparator(next.front())) next.erase(next.begin());
        while (!next.empty() && coop::text::IsSpaceSeparator(next.back())) next.pop_back();
        while (coop::text::ToUtf8(next).size() > kTitleBytes) {
            // One codepoint off the end, a surrogate pair whole.
            const wchar_t last = next.back();
            next.pop_back();
            if (last >= 0xDC00 && last <= 0xDFFF && !next.empty()) next.pop_back();
        }
        if (next == wide) break;
        wide = std::move(next);
    }
    return coop::text::ToUtf8(wide);
}

Refusal Run(const View& main, const View& side, const Options& options, Result& out) {
    Model model;
    const Refusal read = ReadModel(main, side, options.cancel, model);
    out.ofTextures = model.ofSide;
    if (read != Refusal::None) return read;
    Notes& notes = out.notes;
    notes.additiveTriangles = model.additive;
    notes.otherSubmodels = model.otherSubmodels;
    notes.otherSkins = model.otherSkins;

    const std::vector<Role> roles = NameRoles(model.bones);
    Fitted fitted;
    const Refusal fit = FitModel(model, roles, fitted);
    notes.unroledPoints = fitted.unroledPoints;
    notes.largestStretch = fitted.largestStretch;
    notes.feetShortened = fitted.feetShortened;
    if (fit != Refusal::None) return fit;

    std::vector<HoleShare> holes;
    if (const Refusal why = JudgeHoles(model, holes, options.cancel); why != Refusal::None) return why;
    Atlas atlas;
    if (const Refusal why = BuildAtlas(model, options.cancel, atlas); why != Refusal::None) return why;
    notes.shrink = atlas.factor;

    std::vector<uint8_t> file;
    if (const Refusal why = WriteSkin(model, fitted, atlas, holes, CleanTitle(options.title), options.adult,
                                      options.cancel, notes, out.check, file);
        why != Refusal::None)
        return why;
    coop::skin_file::Skin skin;
    out.check = coop::skin_file::Check(file.data(), file.size(), skin);
    if (out.check == coop::skin_file::Refusal::NoJudgement) return Refusal::NoMemory;
    if (out.check != coop::skin_file::Refusal::None) return Refusal::Check;
    if (options.cancel && options.cancel->load(std::memory_order_relaxed)) return Refusal::Cancelled;
    out.file = std::move(file);
    return Refusal::None;
}

}  // namespace

bool HasTitle(const std::string& raw) { return !Cleaned(raw).empty(); }

std::string CleanTitle(const std::string& raw) {
    std::string title = Cleaned(raw);
    return title.empty() ? std::string(kNoTitle) : title;
}

Refusal Convert(const uint8_t* mdl, size_t mdlSize, const uint8_t* textures, size_t texturesSize,
                const Options& options, Result& out) {
    out = {};
    try {
        return Run(View(mdl, mdlSize), View(textures, textures ? texturesSize : 0), options, out);
    } catch (const std::bad_alloc&) {
        out = {};
        return Refusal::NoMemory;
    }
}

const char* RefusalWord(Refusal why, coop::skin_file::Refusal check) {
    if (why == Refusal::Check) return coop::skin_file::RefusalName(check);
    static const char* const kWords[] = {"None",       "Size",    "Head",       "Broken",     "Shape",
                                         "NoTextures", "NoMesh",  "NoPelvis",   "NoSpine",    "NoHead",
                                         "NoThigh",    "NoCalf",  "NoUpperArm", "NoForearm",  "Work",
                                         "Check",      "Cancelled", "NoMemory"};
    static_assert(std::size(kWords) == static_cast<size_t>(Refusal::NoMemory) + 1);
    const auto i = static_cast<size_t>(why);
    return i < std::size(kWords) ? kWords[i] : "?";
}

}  // namespace coop::skin_convert
