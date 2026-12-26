// coop/dev/printer_model_drill_client.cpp -- the guest's half of the printer model drill: it starts an arm, answers the
// offer window (the click the dialog makes, through offer_prompt::PostAnswer) and reads the host's objects against what the
// host says it holds. The arms' steps are printer_model_drill_client_print.cpp and _arms.cpp. See
// coop/dev/printer_model_drill.h.

#include "printer_model_drill_client.h"

#include "printer_drill_detail.h"

#include "coop/content_fetch/content_fetch.h"
#include "coop/content_policy/server_memory.h"
#include "coop/dev/rig_asset_folder.h"
#include "coop/player/players_registry.h"
#include "coop/props/printer_models.h"

#include "ui/native_dialog.h"
#include "ui/native_pointer.h"

#include <chrono>
#include <string>

namespace coop::dev::printer_model_drill::detail {

namespace CF  = coop::content_fetch;
namespace CP  = coop::content_policy;
namespace ND  = ui::native_dialog;
namespace OP  = coop::content_policy::offer_prompt;
namespace PDD = coop::dev::printer_drill::detail;
namespace PM  = coop::printer_models;
namespace SM  = coop::content_policy::server_memory;

namespace guest {
namespace {

C g_step = C::Start;
int g_ticks = 0;
uint64_t g_answeredAt = 0;
bool g_pictureLogged = false;

uint64_t NowMs() {
    return static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
}

void Start() {
    if (!PDD::ClientMayStart() || !Me()) {
        Late("the guest's world never came up", kJoinBoundMs);
        return;
    }
    std::string dir, why;
    if (!coop::dev::rig_asset_folder::Check(&dir, &why)) {
        Invalid("%s", why.c_str());
        return;
    }
    const Arm arm = ArmOf();
    const bool asks = arm == Arm::Print || arm == Arm::Join || arm == Arm::Late;
    if (CP::CurrentMode() != (asks ? CP::Mode::Ask : CP::Mode::All)) {
        Invalid("the arm needs content.custom=%s on the guest", asks ? "ask" : "all");
        return;
    }
    if (asks && (SM::Remembered(CP::HostKey(), CP::Kind::Models) != SM::Answer::Unasked ||
                 SM::Remembered(CP::HostKey(), CP::Kind::Pictures) != SM::Answer::Unasked)) {
        CP::ForgetRemembered();
        Invalid("this host was already answered on this PC -- forgotten now, run again");
        return;
    }
    switch (arm) {
    case Arm::Print: CGo(Life() == 2 ? C::Kept : C::Job); return;
    case Arm::Join: CGo(C::Window); return;
    case Arm::Off: CGo(C::OffA); return;
    case Arm::Bad: CGo(C::Six); return;
    case Arm::Late: CGo(C::Quiet); return;
    default: return;
    }
}

}  // namespace

void CGo(C c) {
    g_step = c;
    g_ticks = 0;
    Go();
}

int Ticks() { return ++g_ticks; }

void* Me() { return coop::players::Registry::Get().Local(); }

bool Here(char tag, Object& obj, Shape& shape) {
    if (!ReadObject(tag, obj)) return false;
    if (PM::HasModel(obj.name)) {
        Invalid("the guest's own library holds a model of the host's");
        return false;
    }
    void* const a = ActorOfEid(obj.eid);
    return a && ReadShape(a, shape);
}

bool Same(char tag, const Shape& shape) {
    std::string diff;
    if (!shape.s.loaded || !DiffShape(tag, shape, &diff)) return false;
    if (diff.empty()) {
        Fact("object %c is the host's: %d section(s), %d hull(s), lamp %.0f", tag, shape.s.sections, shape.s.hulls,
             shape.s.lampIntensity);
        return true;
    }
    Fail("object %c: %s", tag, diff.c_str());
    return false;
}

bool IsBox(const Shape& s) { return !s.s.loaded && s.s.sections == 1; }

bool ListsUp(OP::Snapshot& snap, bool pictures) {
    return ND::IsShown() && OP::Read(snap) && snap.present[kModels] && (!pictures || snap.present[kPictures]);
}

bool StartsTicked(const OP::Snapshot& snap, size_t kind) {
    return CP::answer_rule::TickStarts(snap.entry[kind].inForce);
}

void Download(const OP::Snapshot& snap, bool pictures, bool models) {
    CP::answer_rule::Click click;
    click.button = CP::answer_rule::Button::Download;
    for (size_t i = 0; i < CP::kKindCount; ++i) {
        if (!snap.present[i]) continue;
        const bool ticked = i == kPictures ? pictures : models;
        click.kind[i] = {ticked ? SM::Answer::Yes : SM::Answer::No, ticked != StartsTicked(snap, i)};
    }
    click.remember = OP::RememberStarts(snap);  // the check row left as it opened
    click.rememberMoved = false;
    Fact("Download with pictures ticked %d, models %d (the window lists %u and %u file(s))", pictures ? 1 : 0,
         models ? 1 : 0, snap.present[kPictures] ? snap.entry[kPictures].listing.count : 0,
         snap.present[kModels] ? snap.entry[kModels].listing.count : 0);
    OP::PostAnswer(snap, click);
    ND::Close();
    g_answeredAt = NowMs();
}

uint32_t Landed(CP::Kind kind) { return CF::CountsOf(static_cast<uint8_t>(kind)).landed; }

}  // namespace guest

void ClientStep() {
    using namespace guest;
    if (g_answeredAt && !g_pictureLogged && Landed(CP::Kind::Pictures) > 0) {
        g_pictureLogged = true;
        Fact("a picture named meanwhile waited %llu ms after the yes", static_cast<unsigned long long>(NowMs() - g_answeredAt));
    }
    if (g_step == C::Start) Start();
    else if (!PrintStep(g_step) && !ArmsStep(g_step)) LateStep(g_step);
}

void ClientCleanup() {
    guest::PrintCleanup();
    guest::ArmsCleanup();
    HandsCleanup();
    OP::Snapshot snap;
    if (OP::Read(snap)) ND::Close();
    ui::native_pointer::Release();
}

void ResetClient() {
    guest::g_step = guest::C::Start;
    guest::g_ticks = 0;
    guest::g_answeredAt = 0;
    guest::g_pictureLogged = false;
    guest::PrintReset();
    guest::ArmsReset();
    guest::LateReset();
}

}  // namespace coop::dev::printer_model_drill::detail
