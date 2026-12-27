// ui/skins_screen/convert_words.cpp -- see ui/skins_screen/convert_words.h. A value added to one of the three enums
// must get its text here, or be named as never shown: the compiler refuses the switch that leaves it out.

#include "ui/skins_screen/convert_words.h"

#include "l10n/l10n.h"
#include "ue_wrap/core/log.h"

#include <mutex>

#pragma warning(error : 4062)   // an enumerator with no case in a switch without a default

namespace ui::convert_words {
namespace {

namespace CL = ui::convert_list;
namespace CV = coop::skin_convert;
namespace SF = coop::skin_file;
namespace SI = coop::skin_import;

const char* NoMemory() { return l10n::T("Not enough memory. Try again."); }

// The made file failed the skin file's check.
const char* OfCheck(SF::Refusal check) {
    switch (check) {
    case SF::Refusal::None: return "";   // never shown here: a refusal of the check names its rule
    case SF::Refusal::Size:
    case SF::Refusal::Counts:
    case SF::Refusal::Picture:
        return l10n::T("The model has too many polygons or too large a picture.");
    case SF::Refusal::NoJudgement: return NoMemory();
    case SF::Refusal::Head:
    case SF::Refusal::Newer:
    case SF::Refusal::Title:
    case SF::Refusal::Index:
    case SF::Refusal::Weight:
    case SF::Refusal::Normal:
    case SF::Refusal::Place:
    case SF::Refusal::Reach:
    case SF::Refusal::Surface:
    case SF::Refusal::Lean:
    case SF::Refusal::Work:
    case SF::Refusal::Wall:
    case SF::Refusal::NoBody:
        return l10n::T("The body is not shaped like a player's.");
    }
    return "";
}

// The converter's refusal of the model or of its textures' file.
std::string OfModel(const SI::Outcome& outcome, const std::string& model) {
    switch (outcome.why) {
    case CV::Refusal::None:
    case CV::Refusal::Cancelled: return {};   // never shown here: no refusal, and the process is ending
    case CV::Refusal::Size:
        return outcome.tooLarge ? l10n::T("The file is larger than 32 MB.")
                                : l10n::T("The file is empty or cut short.");
    case CV::Refusal::Head: return l10n::T("Not a Half-Life model (.mdl, version 10).");
    case CV::Refusal::Broken:
    case CV::Refusal::Shape:
    case CV::Refusal::Work: return l10n::T("The file is damaged or too complex.");
    case CV::Refusal::NoTextures: {
        char line[1024];
        if (l10n::Fmt(line, sizeof(line), l10n::T("The textures are missing: %sT.mdl must lie beside the model."),
                      model.c_str()) < 0)
            return {};
        return line;
    }
    case CV::Refusal::NoMesh: return l10n::T("The model has nothing to show.");
    case CV::Refusal::NoPelvis: return l10n::T("The skeleton does not fit: no bone for the pelvis.");
    case CV::Refusal::NoSpine: return l10n::T("The skeleton does not fit: no bone for the spine.");
    case CV::Refusal::NoHead: return l10n::T("The skeleton does not fit: no bone for the head.");
    case CV::Refusal::NoThigh: return l10n::T("The skeleton does not fit: no bone for the thigh.");
    case CV::Refusal::NoCalf: return l10n::T("The skeleton does not fit: no bone for the calf.");
    case CV::Refusal::NoUpperArm: return l10n::T("The skeleton does not fit: no bone for the upper arm.");
    case CV::Refusal::NoForearm: return l10n::T("The skeleton does not fit: no bone for the forearm.");
    case CV::Refusal::Check: return OfCheck(outcome.check);
    case CV::Refusal::NoMemory: return NoMemory();
    }
    return {};
}

std::string OfEnd(const SI::Outcome& outcome, const std::string& model) {
    switch (outcome.end) {
    case SI::End::Made:
    case SI::End::Held:
    case SI::End::OldStays:
    case SI::End::Stopped: return {};   // never shown here: a made skin, a rename's end, and the process is ending
    case SI::End::Refused: return OfModel(outcome, model);
    case SI::End::CannotRead: return l10n::T("The file cannot be opened.");
    case SI::End::CannotWrite: return l10n::T("The skin cannot be saved in the folder \"skins\".");
    case SI::End::NoMemory: return NoMemory();
    }
    return {};
}

}  // namespace

std::string Refused(const SI::Outcome& outcome, const std::string& model) {
    const std::string reason = OfEnd(outcome, model);
    if (reason.empty() || !outcome.ofTextures) return reason;
    const std::string file = model + "T.mdl";
    char line[1024];
    if (l10n::Fmt(line, sizeof(line), l10n::Tc("a file and why it is refused", "%1$s: %2$s"), file.c_str(),
                  reason.c_str()) < 0)
        return reason;
    return line;
}

std::vector<std::string> Notes(const SI::Outcome& outcome) {
    std::vector<std::string> lines;
    if (outcome.end != SI::End::Made && outcome.end != SI::End::Held) return lines;
    if (outcome.end == SI::End::Held) lines.push_back(l10n::T("You already have this skin."));
    const CV::Notes& notes = outcome.notes;
    if (notes.additiveTriangles || notes.clearTriangles) lines.push_back(l10n::T("See-through parts were left out."));
    if (notes.chromeTriangles) lines.push_back(l10n::T("Shiny parts look flat."));
    if (notes.holeTriangles) lines.push_back(l10n::T("Holes in the texture were filled."));
    if (notes.shrink < 1.0) lines.push_back(l10n::T("The texture was made smaller."));
    if (notes.otherSubmodels || notes.otherSkins)
        lines.push_back(l10n::T("The model has other looks; the first was taken."));
    return lines;
}

std::string Told(CL::Said said) {
    switch (said) {
    case CL::Said::Nothing: return {};
    case CL::Said::NoModel: return l10n::T("There is no .mdl file there.");
    case CL::Said::Network: return l10n::T("Copy the file to this PC first.");
    case CL::Said::Unread: return l10n::T("This folder could not be read to its end.");
    case CL::Said::Large: {
        char line[256];
        if (l10n::Fmt(line, sizeof(line), l10n::T("Too many files there: only the first %d were looked at."),
                      CL::kMostLooked) < 0)
            return {};
        return line;
    }
    case CL::Said::Full: {
        char line[256];
        if (l10n::Fmt(line, sizeof(line), l10n::T("The list holds at most %d models."), CL::kMostRows) < 0) return {};
        return line;
    }
    }
    return {};
}

const char* NoName() { return l10n::T("Give it a name."); }

bool RunSelftest() {
    static std::once_flag once;
    static bool verdict = false;
    std::call_once(once, [] {
        int total = 0, pass = 0;
        std::string firstFail;
        const auto expect = [&](bool ok, const char* what, int value) {
            ++total;
            if (ok) ++pass;
            else if (firstFail.empty()) firstFail = std::string(what) + " " + std::to_string(value);
        };
        const auto refusedFor = [](CV::Refusal why, SF::Refusal check) {
            SI::Outcome o;
            o.end = SI::End::Refused;
            o.why = why;
            o.check = check;
            return Refused(o, "m");
        };

        for (int i = 0; i <= static_cast<int>(CV::Refusal::NoMemory); ++i) {
            const auto why = static_cast<CV::Refusal>(i);
            const bool never = why == CV::Refusal::None || why == CV::Refusal::Cancelled;
            const SF::Refusal check = why == CV::Refusal::Check ? SF::Refusal::Lean : SF::Refusal::None;
            expect(refusedFor(why, check).empty() == never, "a converter's refusal", i);
        }
        for (int i = 0; i <= static_cast<int>(SF::Refusal::NoJudgement); ++i) {
            const auto check = static_cast<SF::Refusal>(i);
            expect(refusedFor(CV::Refusal::Check, check).empty() == (check == SF::Refusal::None),
                   "a rule of the skin file's check", i);
        }
        for (int i = 0; i <= static_cast<int>(SI::End::Stopped); ++i) {
            SI::Outcome o;
            o.end = static_cast<SI::End>(i);
            o.why = CV::Refusal::Head;
            const bool never = o.end == SI::End::Made || o.end == SI::End::Held || o.end == SI::End::OldStays ||
                               o.end == SI::End::Stopped;
            expect(Refused(o, "m").empty() == never, "an import's end", i);
        }

        SI::Outcome textures;
        textures.end = SI::End::Refused;
        textures.why = CV::Refusal::Head;
        textures.ofTextures = true;
        expect(Refused(textures, "gman").find("gmanT.mdl") != std::string::npos, "the textures' file is named", 0);
        textures.why = CV::Refusal::NoTextures;
        textures.ofTextures = false;
        expect(Refused(textures, "gman").find("gmanT.mdl") != std::string::npos, "the missing file is named", 0);
        textures.why = CV::Refusal::Size;
        const std::string small = Refused(textures, "m");
        textures.tooLarge = true;
        expect(!small.empty() && Refused(textures, "m") != small, "too large and too small are told apart", 0);

        SI::Outcome made;
        made.end = SI::End::Made;
        expect(Notes(made).empty(), "a skin with nothing changed has no line", 0);
        made.notes.additiveTriangles = made.notes.chromeTriangles = made.notes.holeTriangles = 1;
        made.notes.otherSkins = 1;
        made.notes.shrink = 0.5;
        made.notes.unroledPoints = 1;
        made.notes.feetShortened = true;
        expect(Notes(made).size() == 5, "one line for each change that is said", 0);
        made.end = SI::End::Held;
        expect(Notes(made).size() == 6, "a held skin says that too", 0);
        made.end = SI::End::Refused;
        expect(Notes(made).empty(), "no lines under a refused one", 0);

        for (int i = 0; i <= static_cast<int>(CL::Said::Large); ++i)
            expect(Told(static_cast<CL::Said>(i)).empty() == (static_cast<CL::Said>(i) == CL::Said::Nothing),
                   "what an Add left out", i);

        verdict = firstFail.empty();
        if (verdict) UE_LOGI("convert_words selftest: %d/%d PASS", pass, total);
        else UE_LOGE("convert_words selftest FAIL: %s (%d of %d passed)", firstFail.c_str(), pass, total);
    });
    return verdict;
}

}  // namespace ui::convert_words
