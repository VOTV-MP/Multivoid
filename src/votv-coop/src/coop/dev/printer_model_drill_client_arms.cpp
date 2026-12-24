// coop/dev/printer_model_drill_client_arms.cpp -- the guest's steps of the join arm (a window that lists pictures and
// models, answered apart and held over a reopen), the off arm (boxes under off, models under all, two lamps for an edited
// cfg) and the bad arm (six broken files refused by rule). See coop/dev/printer_model_drill.h.

#include "printer_model_drill_client.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/content_policy/offer.h"
#include "coop/content_policy/server_memory.h"
#include "coop/printer_model/model_refusal.h"
#include "coop/printer_model/printer_model.h"
#include "ui/native_dialog.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

namespace coop::dev::printer_model_drill::detail::guest {

namespace CFG = coop::config;
namespace CP  = coop::content_policy;
namespace CR  = ::coop::config_registry;
namespace MD  = coop::printer_model;
namespace ND  = ui::native_dialog;
namespace OF  = coop::content_policy::offer;
namespace OP  = coop::content_policy::offer_prompt;
namespace SM  = coop::content_policy::server_memory;

namespace {

constexpr double kFrameMaxMs = 100.0;

bool g_modeSet = false;
uint32_t g_six[6] = {};
double g_worstMs = 0.0;
std::optional<std::chrono::steady_clock::time_point> g_lastTick;

// ---- the join arm -----------------------------------------------------------------------------------------------------------

void Window() {
    OP::Snapshot snap;
    if (!ND::IsShown() || !OP::Read(snap)) {
        Late("no offer window opened for the guest", kJoinBoundMs);
        return;
    }
    const uint32_t models = snap.present[kModels] ? snap.entry[kModels].listing.count : 0;
    if (!snap.present[kPictures] || !snap.present[kModels] || models < 3) {
        Fail("the window lists pictures %d and %u model file(s), and the host names a picture and three models",
             snap.present[kPictures] ? 1 : 0, models);
        return;
    }
    if (Landed(CP::Kind::Pictures) || Landed(CP::Kind::Models)) {
        Fail("a file was downloaded before any answer");
        return;
    }
    Download(snap, false, true);
    CGo(C::Applied);
}

bool AnswersStand() {
    return CP::AnswerInForce(CP::Kind::Pictures) == SM::Answer::No && CP::AnswerInForce(CP::Kind::Models) == SM::Answer::Yes;
}

void Applied() {
    if (AnswersStand()) {
        CGo(C::Models);
    } else if (Ticks() > kSettleTicks) {
        Fail("models yes, pictures no was answered, and pictures stand %d, models %d (1 yes, 2 no)",
             static_cast<int>(CP::AnswerInForce(CP::Kind::Pictures)), static_cast<int>(CP::AnswerInForce(CP::Kind::Models)));
    }
}

bool BothShow() {
    Object a, b;
    Shape sa, sb;
    return Here('a', a, sa) && Here('b', b, sb) && sa.s.loaded && sb.s.loaded;
}

void Models() {
    Object a, b;
    Shape sa, sb;
    if (!Here('a', a, sa) || !Here('b', b, sb) || !Same('a', sa) || !Same('b', sb)) {
        if (!Ended()) Late("the two objects never showed their models");
        return;
    }
    if (!OF::Reopen()) {
        Invalid("the offer window could not be opened again");
        return;
    }
    CGo(C::Reopened);
}

void Reopened() {
    OP::Snapshot snap;
    if (!ListsUp(snap, true)) {
        Late("the reopened window never listed pictures and models");
        return;
    }
    if (snap.entry[kPictures].inForce != SM::Answer::No || snap.entry[kModels].inForce != SM::Answer::Yes) {
        Fail("the reopened window does not start from pictures no and models yes");
        return;
    }
    Download(snap, StartsTicked(snap, kPictures), StartsTicked(snap, kModels));
    CGo(C::Nothing);
}

void Nothing() {
    if (Landed(CP::Kind::Pictures)) {
        Fail("a picture was downloaded after pictures no");
        return;
    }
    if (Ticks() < 3 * kSettleTicks) return;
    if (!AnswersStand() || !BothShow()) {
        Fail("a reopened window's Download changed what stood");
        return;
    }
    Say("done join");
    Finish();
}

// ---- the off arm ------------------------------------------------------------------------------------------------------------

void SetCustom(const char* value) {
    g_modeSet = true;
    if (CFG::SetValue(CR::rows::content_custom, value) == CFG::SetResult::Refused) Invalid("content.custom=%s was refused", value);
    else Fact("content.custom=%s", value);
}

void OffA() {
    Object a;
    Shape s;
    if (!Here('a', a, s) || !Same('a', s)) {
        if (!Ended()) Late("the object never showed its model");
        return;
    }
    SetCustom("off");
    CGo(C::OffBox);
}

void OffBox() {
    Object a;
    Shape s;
    if (Here('a', a, s) && IsBox(s)) {
        Fact("off: the object is a box");
        SetCustom("all");
        CGo(C::OffBack);
    } else if (Ticks() > kFollowTicks) {
        Fail("content.custom=off and the object is no box (%d section(s))", s.s.sections);
    }
}

void OffBack() {
    Object a;
    Shape s;
    if (Here('a', a, s) && s.s.loaded) {
        if (!Same('a', s)) return;
        Say("off-ok");
        CGo(C::OffB);
    } else if (Ticks() > kFollowTicks) {
        Fail("content.custom=all and the object stayed a box");
    }
}

void OffB() {
    Object a, b;
    Shape sa, sb;
    if (!Here('b', b, sb) || !Same('b', sb) || !Here('a', a, sa)) {
        if (!Ended()) Late("the second print's object never stood", kPrintBoundMs);
        return;
    }
    if (!sa.s.loaded || std::fabs(sa.s.lampIntensity - sb.s.lampIntensity) < 1.f) {
        Fail("two objects of an edited lamp do not hold two lamps (%.0f and %.0f)", sa.s.lampIntensity, sb.s.lampIntensity);
        return;
    }
    Fact("two objects, two lamps: %.0f and %.0f", sa.s.lampIntensity, sb.s.lampIntensity);
    Say("done off");
    Finish();
}

// ---- the bad arm ------------------------------------------------------------------------------------------------------------

// The longest gap between two of the drill's ticks, from the arm's start: a frame that read a forged file is one of them.
void TimeFrame() {
    const auto now = std::chrono::steady_clock::now();
    if (g_lastTick) g_worstMs = std::max(g_worstMs, std::chrono::duration<double, std::milli>(now - *g_lastTick).count());
    g_lastTick = now;
}

void Six() {
    if (!g_lastTick && !MD::dev::RefusedRules().empty()) {
        Invalid("a forged file was refused before the guest's frames were timed");
        return;
    }
    TimeFrame();
    std::string rest;
    if (!Rest("six ", &rest)) {
        Late("the host's six objects were never said", kJoinBoundMs);
        return;
    }
    std::istringstream in(rest);
    for (uint32_t& eid : g_six)
        if (!(in >> eid)) return;
    for (const uint32_t eid : g_six)
        if (!ActorOfEid(eid)) {
            Late("the six copies never stood");
            return;
        }
    CGo(C::Refused);
}

void Refused() {
    TimeFrame();
    int models = 0, boxes = 0;
    for (const uint32_t eid : g_six) {
        Shape s;
        if (!ReadShape(ActorOfEid(eid), s)) continue;
        if (s.s.loaded) ++models;
        else if (IsBox(s)) ++boxes;
    }
    if (models) {
        Fail("a forged file was taken: %d of the six show a model", models);
        return;
    }
    std::vector<std::string> rules = MD::dev::RefusedRules();
    if (rules.size() < 6) {
        Late("six forged files were never all refused");
        return;
    }
    if (Ticks() < kSettleTicks) return;
    using MR = MD::Refusal;
    std::vector<std::string> want;
    for (const MR r : {MR::BadName, MR::BadNumber, MR::Bomb, MR::TooLarge, MR::ImageSize, MR::BadRole})
        want.emplace_back(MD::RefusalName(r));
    std::sort(want.begin(), want.end());
    std::sort(rules.begin(), rules.end());
    if (rules != want) {
        std::string got;
        for (const std::string& r : rules) got += (got.empty() ? "" : "; ") + r;
        Fail("the refusals were not each rule once: %s", got.c_str());
        return;
    }
    if (boxes != 6) {
        Fail("%d of the six stayed boxes", boxes);
        return;
    }
    if (g_worstMs > kFrameMaxMs) {
        Fail("a frame of %.0f ms while the forged files were read", g_worstMs);
        return;
    }
    Fact("six refused, six boxes, worst frame %.0f ms", g_worstMs);
    Say("done bad");
    Finish();
}

}  // namespace

bool ArmsStep(C c) {
    switch (c) {
    case C::Window: Window(); return true;
    case C::Applied: Applied(); return true;
    case C::Models: Models(); return true;
    case C::Reopened: Reopened(); return true;
    case C::Nothing: Nothing(); return true;
    case C::OffA: OffA(); return true;
    case C::OffBox: OffBox(); return true;
    case C::OffBack: OffBack(); return true;
    case C::OffB: OffB(); return true;
    case C::Six: Six(); return true;
    case C::Refused: Refused(); return true;
    default: return false;
    }
}

// content.custom goes back to what the guest's ini says.
void ArmsCleanup() {
    if (g_modeSet) CFG::ResetValue(CR::rows::content_custom);
    g_modeSet = false;
}

void ArmsReset() {
    for (uint32_t& e : g_six) e = 0;
    g_worstMs = 0.0;
    g_lastTick.reset();
}

}  // namespace coop::dev::printer_model_drill::detail::guest
