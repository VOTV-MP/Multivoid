// coop/dev/printer_model_drill_client_arms.cpp -- the guest's steps of the join arm (a window that lists pictures and
// models, answered apart and held over a reopen, and the running job's mirror), the off arm (boxes under off, models under
// all, two lamps for an edited cfg) and the bad arm (six broken files refused by rule, with no frame held up by reading
// them). See coop/dev/printer_model_drill.h.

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
#include <deque>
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
constexpr size_t kBaseFrames = 600;   // timed before the host is asked for the six, and the most kept to compare with

bool g_modeSet = false;
uint32_t g_six[6] = {};
std::deque<double> g_before;          // ms of the frames before the first forged object stood here, the newest last
int g_windowFrames = 0;               // frames from that one to the sixth refusal
double g_windowMs = 0.0;              // and the worst of them
bool g_baseSaid = false, g_window = false, g_windowShut = false;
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
        CGo(C::JoinMirror);
    } else if (Ticks() > kSettleTicks) {
        Fail("models yes, pictures no was answered, and pictures stand %d, models %d (1 yes, 2 no)",
             static_cast<int>(CP::AnswerInForce(CP::Kind::Pictures)), static_cast<int>(CP::AnswerInForce(CP::Kind::Models)));
    }
}

// After the yes: the mirror of the running job, which this joiner was handed, draws the model on its printer.
void JoinMirror() {
    if (JobSaid() && MirrorShows()) CGo(C::Models);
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
    if (std::fabs(sb.s.lampIntensity - kEditedLamp) >= 1.f) {
        Fail("the second print's object holds a lamp of %.0f, and the host's cfg was rewritten to %d", sb.s.lampIntensity,
             kEditedLamp);
        return;
    }
    Fact("two objects, two lamps: %.0f and %.0f", sa.s.lampIntensity, sb.s.lampIntensity);
    Say("done off");
    Finish();
}

// ---- the bad arm ------------------------------------------------------------------------------------------------------------

// The gap since the drill's last tick: a frame before the first forged object stood here, or one of those from it to the
// sixth refusal, among them every frame that read a forged file.
void TimeFrame() {
    if (g_windowShut) return;
    const auto now = std::chrono::steady_clock::now();
    g_window = g_window || Boxes() > 0;
    if (g_lastTick) {
        const double ms = std::chrono::duration<double, std::milli>(now - *g_lastTick).count();
        if (g_window) {
            ++g_windowFrames;
            g_windowMs = std::max(g_windowMs, ms);
        } else {
            g_before.push_back(ms);
            if (g_before.size() > kBaseFrames) g_before.pop_front();
        }
    }
    g_lastTick = now;
    g_windowShut = MD::dev::RefusedRules().size() >= 6;
}

void Six() {
    TimeFrame();
    if (!g_window && !MD::dev::RefusedRules().empty()) {
        Invalid("a forged file was refused before any forged object stood here");
        return;
    }
    if (!g_baseSaid && g_before.size() >= kBaseFrames) {
        g_baseSaid = true;
        Say("bad-timed");
    }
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
    if (Landed(CP::Kind::Models)) {  // the six are all this arm offers
        Fail("a forged file passed the guest's check");
        return;
    }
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
    // Against the worst of as many frames just before, so a box that hitches anyway is no finding.
    const size_t n = std::min(static_cast<size_t>(g_windowFrames), g_before.size());
    if (n == 0) {
        Invalid("no frame was timed before the first forged object stood here");
        return;
    }
    double base = 0.0;
    for (size_t i = g_before.size() - n; i < g_before.size(); ++i) base = std::max(base, g_before[i]);
    if (g_windowMs > kFrameMaxMs && g_windowMs > 2.0 * base) {
        Fail("a frame of %.0f ms while the forged files were read, and %.0f ms at worst in the %zu frames before",
             g_windowMs, base, n);
        return;
    }
    Fact("six refused, six boxes; worst frame %.0f ms of %d from the first forged object to the sixth refusal, %.0f ms of "
         "the %zu before", g_windowMs, g_windowFrames, base, n);
    Say("done bad");
    Finish();
}

}  // namespace

bool ArmsStep(C c) {
    switch (c) {
    case C::Window: Window(); return true;
    case C::Applied: Applied(); return true;
    case C::JoinMirror: JoinMirror(); return true;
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
    g_before.clear();
    g_windowFrames = 0;
    g_windowMs = 0.0;
    g_baseSaid = g_window = g_windowShut = false;
    g_lastTick.reset();
}

}  // namespace coop::dev::printer_model_drill::detail::guest
