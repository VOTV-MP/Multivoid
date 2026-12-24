// coop/dev/printer_model_drill_host.cpp -- the host's half of the printer model drill: it writes the models, stands printed
// objects of them and prints, says what it holds of each, and counts what a host with no guest reads. The guest judges what it
// sees and says when a leg is done; the host then says PASS. See coop/dev/printer_model_drill.h.

#include "printer_model_drill_detail.h"

#include "printer_drill_detail.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/printer_model_forge.h"
#include "coop/dev/rig_asset_folder.h"
#include "coop/element/registry.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/props/printer_models.h"
#include "coop/props/printer_sync.h"
#include "coop/session/host_world_settle.h"
#include "coop/text/utf8_codec.h"

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/devices/asset_folder_scope.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_procmesh.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>

namespace coop::dev::printer_model_drill::detail {

namespace AF  = ue_wrap::asset_folder_scope;
namespace E   = ue_wrap::engine;
namespace N   = coop::net;
namespace PDD = coop::dev::printer_drill::detail;
namespace PD  = ue_wrap::printed_model;
namespace PM  = coop::printer_models;
namespace PS  = coop::printer_sync::dev;
namespace PX  = ue_wrap::engine::procmesh;

namespace {

constexpr uint32_t kSamplesALine = 100;  // about ten seconds of a print
constexpr float kPrinterGapCm = 100.f;  // off: between the printer asked to print and the one the screen looks at

enum class H {
    Start, Lone, Guest, Picture, Press, Job, End, Held, Leaving, Alone, AlonePrint, Rejoin,  // print (Picture, Press: join too)
    Edit,                                                                 // off
    Done
};

H g_h = H::Start;
std::wstring g_root;               // the rig's asset folder
uint32_t g_printer = 0;            // the printer pressed, or asked to print
bool g_spawnedPrinter = false;
ue_wrap::CachedObjRef g_askedOn, g_watched;  // off: the printer a guest's ask prints on, and the one the screen looks at
uint16_t g_job = 0;
bool g_heldOk = false;             // the guest said its held leg is done; read while it is in, for the chat empties as it leaves
uint32_t g_obj[6] = {};            // the eids of the objects stood, by the order of their tags
uint64_t g_foldersBase = 0, g_scopesBase = 0;  // the counts as the host was left alone
uint32_t g_loneEid = 0;            // the object the host stands alone
bool g_aloneJob = false;           // the print alone has started
uint16_t g_saidJob = 0, g_saidSample = 0;  // the last progress line of a print
int g_ticks = 0;
Shape g_atLeave[3];                // the objects a, b, c as the guest left

void HGo(H h) {
    g_h = h;
    Go();
}

const char* PressKey() { return ArmOf() == Arm::Join ? "c" : "a"; }

bool RigRoot() {
    std::string dir, why;
    if (!coop::dev::rig_asset_folder::Check(&dir, &why)) {
        Invalid("%s", why.c_str());
        return false;
    }
    g_root = coop::text::FromUtf8Lossy(dir.data(), dir.size());
    std::replace(g_root.begin(), g_root.end(), L'/', L'\\');  // the fixtures' writers take back slashes alone
    return true;
}

// A printed object of the model of `key`, stood `ahead` and `aside` cm of the host's player and loaded with its own cfg,
// with the fixture's two sections and a texture on each. Its element id, 0 with INVALID said.
uint32_t Stand(const char* key, float ahead, float aside) {
    void* const me = coop::players::Registry::Get().Local();
    ue_wrap::FVector at{};
    if (!me || !E::TryGetActorLocation(me, at)) {
        Invalid("the host's player could not be placed");
        return 0;
    }
    const ue_wrap::FVector f = E::GetActorForwardVector(me);
    void* const a = PD::Spawn(ModelName(key), {at.X + f.X * ahead - f.Y * aside, at.Y + f.Y * ahead + f.X * aside, at.Z}, {});
    PD::State s;
    if (!a || !PD::Load(a, true) || !PD::Read(a, s) || !s.loaded || s.sections != kModelSections) {
        Invalid("the host's printed object of model %s did not load two sections", key);
        return 0;
    }
    if (s.diffuseSizes.size() != static_cast<size_t>(kModelSections) ||
        !std::all_of(s.diffuseSizes.begin(), s.diffuseSizes.end(), [](int width) { return width > 0; })) {
        Invalid("the host's printed object of model %s holds no two textures", key);
        return 0;
    }
    const auto eid = coop::element::Registry::Get().EidForActor(a);
    if (eid == coop::element::kInvalidId) {
        Invalid("the host's printed object of model %s got no element", key);
        return 0;
    }
    return static_cast<uint32_t>(eid);
}

void Destroy(uint32_t eid) {
    if (void* const a = ActorOfEid(eid)) E::DestroyActor(a);
}

// A host with no guest: nothing of a model is read for anyone. The counts were taken as it was left alone.
bool NothingRead(const char* when) {
    const uint64_t read = PM::FoldersRead() - g_foldersBase, opened = AF::ScopesOpened() - g_scopesBase;
    if (read == 0 && opened == 0) return true;
    Fail("with no guest %s the host read %llu model folder(s) and opened %llu scope(s)", when,
         static_cast<unsigned long long>(read), static_cast<unsigned long long>(opened));
    return false;
}

// Presses print for the model of `key` on a printer (spawned when the world has none). False while there is no printer
// yet or with a verdict said.
bool Print(const char* key) {
    void* const printer = PDD::PrinterWithEid(&g_printer);
    if (!printer) {
        if (!g_spawnedPrinter) {
            PDD::SpawnPrinter();
            g_spawnedPrinter = true;
        }
        Late("no printer with an element came");
        return false;
    }
    if (!PDD::Press(printer, ModelName(key))) {
        Invalid("the host's press on the printer did not run");
        return false;
    }
    Fact("pressed print for model %s on printer eid=%u", key, g_printer);
    return true;
}

// The off arm's two printers. They stand before the guest boots: a printer's BeginPlay presses its own print a second
// later, which would print a model picked on it by then.
bool StandPrinters() {
    g_askedOn.Set(PDD::SpawnPrinter());
    ue_wrap::FVector at{}, size{};
    if (!g_askedOn.Get() || !E::GetActorBounds(g_askedOn.Get(), true, at, size)) {
        Invalid("the host's printer did not spawn, or its size was not read");
        return false;
    }
    // Clear of the first whichever way the host looks: twice the half diagonal, and the gap.
    g_watched.Set(PDD::SpawnPrinter(2.f * std::hypot(size.X, size.Y) + kPrinterGapCm));
    if (g_watched.Get()) return true;
    Invalid("the host's second printer did not spawn");
    return false;
}

// The off arm's print: a guest's ask, made while the host's screen looks at the other printer, which holds a model of its
// own and is where the screen must be again after it. False with a verdict said, or while the asked printer has no element.
bool Ask(const char* key) {
    void* const printer = g_askedOn.Get();
    void* const watched = g_watched.Get();
    const auto eid = printer ? coop::element::Registry::Get().EidForActor(printer) : coop::element::kInvalidId;
    if (!watched || eid == coop::element::kInvalidId) {
        Late("the host's two printers never stood with an element");
        return false;
    }
    g_printer = static_cast<uint32_t>(eid);
    const std::wstring model = ModelName(key);
    std::wstring shown;
    if (!PDD::Select(watched, model) || !PD::ScreenModel(shown) || shown != model) {
        Invalid("the printer the host's screen looks at took no model");
        return false;
    }
    if (!PS::PrintAsAsked(g_printer, model)) {
        Invalid("the host's print for an ask did not run");
        return false;
    }
    if (PD::ScreenPrinter() != watched || !PD::ScreenModel(shown) || shown != model) {
        Fail("after a guest's ask the host's screen is not back on the printer it looked at and that one's model");
        return false;
    }
    Fact("printed as asked for model %s on printer eid=%u, and the screen is back on the other printer", key, g_printer);
    return true;
}

// The running job's lines: the printer, the model of `key` it prints, and what the host's printer draws.
void SayJob(const char* key) {
    Shape mesh;
    void* const m = PrinterMesh(ActorOfEid(g_printer));
    if (!m || PX::Sections(m) != kModelSections || !PX::LocalBounds(m, mesh.centre, mesh.half)) {
        Invalid("the host's printer mesh does not draw the model");
        return;
    }
    const std::wstring model = ModelName(key);
    char line[220];
    std::snprintf(line, sizeof(line), "pmesh %d %.1f %.1f %.1f", PX::Sections(m), mesh.half.X, mesh.half.Y, mesh.half.Z);
    Say(line);
    std::snprintf(line, sizeof(line), "job %u %016llx %s", g_printer, static_cast<unsigned long long>(PM::ModelHash(model)),
                  PM::ToUtf8(model).c_str());
    Say(line);
    Fact("said the job: %s", line);
}

void SayObjects(const char* tags, const char* const* keys) {
    for (int i = 0; tags[i] && !Ended(); ++i) SayObject(tags[i], g_obj[i], ModelName(keys[i]));
}
const char* const kPrintKeys[] = {"a", "b", "b"};  // c is the second object of the second model
const char* const kJoinKeys[] = {"a", "b"};

void Start(coop::net::Session& s) {
    const Arm arm = ArmOf();
    if (!coop::host_world_settle::Settled() || !coop::players::Registry::Get().Local()) {
        Late("the host's world never settled", kJoinBoundMs);
        return;
    }
    if (!RigRoot()) return;
    if (s.connected()) {
        Invalid("a guest was in before the host's fixtures stood");
        return;
    }
    SweepModels(g_root);
    bool ok = true;
    // a is the small one, so a print of it ends soon; c is the larger, so its job outlasts the guest's boot.
    if (arm == Arm::Print)
        ok = WriteModel(g_root, "a", 5000, kPrintedHalfCm) && WriteModel(g_root, "b", 3000) && WriteModel(g_root, "z", 1000);
    if (arm == Arm::Join)
        ok = WriteModel(g_root, "a", 5000, kPrintedHalfCm) && WriteModel(g_root, "b", 3000) &&
             WriteModel(g_root, "c", 1500, 25.f);
    if (arm == Arm::Off) ok = WriteModel(g_root, "a", 5000, kPrintedHalfCm);
    if (arm == Arm::Bad) {
        if (!coop::config::ResolveFlag(::coop::config_registry::rows::prn_forge)) {
            Invalid("the bad arm needs prn_forge=1 on the host");
            return;
        }
        for (const char* key : {"bad1", "bad2", "bad3", "bad4", "bad5", "bad6"}) ok = ok && WriteModel(g_root, key, 1000);
    }
    if (!ok) return;
    switch (arm) {
    case Arm::Print:
        HGo(H::Lone);
        return;
    case Arm::Join:
        g_obj[0] = Stand("a", 300.f, -100.f);
        if (g_obj[0]) g_obj[1] = Stand("b", 300.f, 100.f);
        if (g_obj[1]) HGo(H::Picture);
        return;
    case Arm::Off:
        if (StandPrinters()) HGo(H::Guest);
        return;
    default:
        HGo(H::Guest);
        return;
    }
}

// The guest's world is up and its join settled.
void Guest(coop::net::Session& s) {
    if (!PDD::HostMayStart(s)) {
        Late("the guest never settled in the world", kJoinBoundMs);
        return;
    }
    switch (ArmOf()) {
    case Arm::Print:
        HGo(H::Picture);
        return;
    case Arm::Join: {
        PS::HostJobView v;
        if (!PS::HostJob(v)) {
            Invalid("the running job ended before the guest joined");
            return;
        }
        SayJob("c");
        SayObjects("ab", kJoinKeys);
        HGo(H::Done);
        return;
    }
    case Arm::Off:
        g_obj[0] = Stand("a", 300.f, 0.f);
        if (g_obj[0]) {
            SayObject('a', g_obj[0], ModelName("a"));
            HGo(H::Edit);
        }
        return;
    case Arm::Bad: {
        if (!Seen("bad-timed")) {  // the guest times its frames before the six, to compare with those of their reading
            Late("the guest never timed its frames", kJoinBoundMs);
            return;
        }
        std::string line = "six";
        const char* const keys[] = {"bad1", "bad2", "bad3", "bad4", "bad5", "bad6"};
        for (int i = 0; i < 6; ++i) {
            g_obj[i] = Stand(keys[i], 300.f, -250.f + 100.f * i);
            if (!g_obj[i]) return;
            line += " " + std::to_string(g_obj[i]);
        }
        Say(line);
        HGo(H::Done);
        return;
    }
    default:
        return;
    }
}

void Job(coop::net::Session& s) {
    PS::HostJobView v;
    if (!PS::HostJob(v) || v.printerEid != g_printer) {
        Late("the host's print never became a job");
        return;
    }
    g_job = v.job;
    if (ArmOf() == Arm::Join) {
        if (s.connected()) {
            Invalid("the guest joined before two objects and a job stood");
            return;
        }
        HGo(H::Guest);
        return;
    }
    if (ArmOf() == Arm::Print) SayJob("a");
    HGo(H::End);
}

void JobEnd() {
    PS::HostEndView end;
    if (!PS::HostLastEnd(end) || end.job != g_job) {
        Late("the host's print never ended", kPrintBoundMs);
        return;
    }
    if (end.reason != N::kPrinterJobDone || end.productEid == 0 || !ActorOfEid(end.productEid)) {
        Invalid("the host's print made no object");
        return;
    }
    const char tag = ArmOf() == Arm::Off ? 'b' : 'a';
    g_obj[0] = end.productEid;
    SayObject(tag, end.productEid, ModelName("a"));
    HGo(ArmOf() == Arm::Off ? H::Done : H::Held);
}

// The guest said where it stands and faces: the second model's two objects stand before it and beside that.
void Held() {
    std::string rest;
    if (!Rest("at ", &rest)) {
        Late("the guest never finished its print leg", kPrintBoundMs);
        return;
    }
    const char* p = rest.c_str();
    float v[5] = {};
    for (float& n : v) {
        char* end = nullptr;
        n = static_cast<float>(std::strtod(p, &end));
        p = end;
    }
    const ue_wrap::FVector at{v[0], v[1], v[2]};
    const ue_wrap::FVector f{v[3], v[4], 0.f};
    for (int i = 1; i <= 2; ++i) {
        const float aside = i == 1 ? 0.f : 200.f;
        void* const a = PD::Spawn(ModelName("b"), {at.X + f.X * 130.f - f.Y * aside, at.Y + f.Y * 130.f + f.X * aside, at.Z}, {});
        const auto eid = a && PD::Load(a, true) ? coop::element::Registry::Get().EidForActor(a) : coop::element::kInvalidId;
        if (eid == coop::element::kInvalidId) {
            Invalid("the host's second model's object did not stand");
            return;
        }
        g_obj[i] = static_cast<uint32_t>(eid);
        SayObject(i == 1 ? 'b' : 'c', g_obj[i], ModelName("b"));
        if (Ended()) return;
    }
    HGo(H::Leaving);
}

// Before any guest joined: a model stood and loaded, and some ticks on nothing was read.
void Lone(coop::net::Session& s) {
    if (s.connected()) {
        Invalid("a guest joined before the host's alone leg ended");
        return;
    }
    if (!g_loneEid) {
        g_loneEid = Stand("z", 250.f, 300.f);
        return;
    }
    if (++g_ticks < kSettleTicks || !NothingRead("before any joined")) return;
    Fact("with no guest before any joined: the host loaded a model, and nothing was read");
    Destroy(g_loneEid);
    HGo(H::Guest);
}

// The guest is gone: the host prints alone.
void AloneAfter() {
    g_ticks = 0;
    if (Print("a")) HGo(H::AlonePrint);
}

// The print alone is watched to its end, and some ticks past it, with no guest: nothing was read, and what stood for the
// guest is as it was. A guest back sooner leaves the end unwatched.
void AlonePrint(coop::net::Session& s) {
    if (s.connected()) {
        Invalid(g_aloneJob ? "the guest came back before the print alone ended"
                           : "the guest came back before the host's print alone started");
        return;
    }
    if (!NothingRead("after the last left")) return;
    PS::HostJobView v;
    const bool running = PS::HostJob(v) && v.printerEid == g_printer;
    g_aloneJob = g_aloneJob || running;
    if (running || !g_aloneJob) {
        Late("the host's print alone never ended", kPrintBoundMs);
        return;
    }
    if (++g_ticks < kSettleTicks) return;
    for (int i = 0; i < 3; ++i) {
        Shape now;
        if (!ReadShape(ActorOfEid(g_obj[i]), now) || now.s.sections != g_atLeave[i].s.sections ||
            now.s.hulls != g_atLeave[i].s.hulls) {
            Fail("the host's object %c is not as it was when the guest left", "abc"[i]);
            return;
        }
    }
    Fact("with no guest after the last left: the host printed to the end, and nothing was read");
    HGo(H::Rejoin);
}

// A print is minutes of waiting: a line every hundred of its samples, so a running print is never read as a hung drill.
void Progress() {
    PS::HostJobView v;
    if (!PS::HostJob(v) || (v.job == g_saidJob && static_cast<uint16_t>(v.seq - g_saidSample) < kSamplesALine)) return;
    g_saidJob = v.job;
    g_saidSample = v.seq;
    Fact("the print runs: job %u at sample %u", static_cast<unsigned>(v.job), static_cast<unsigned>(v.seq));
}
}  // namespace

void HostStep(coop::net::Session& s) {
    Progress();
    if (ArmOf() == Arm::Bad && coop::dev::printer_model_forge::Failed()) {
        Invalid("a forged file could not be made on the host");
        return;
    }
    switch (g_h) {
    case H::Start:
        Start(s);
        return;
    case H::Lone:
        Lone(s);
        return;
    case H::Guest:
        Guest(s);
        return;
    case H::Picture:
        if (HangPicture(g_root) == 1) HGo(H::Press);
        else Late("the picture was never hung");
        return;
    case H::Press:
        if (ArmOf() == Arm::Off ? Ask(PressKey()) : Print(PressKey())) HGo(H::Job);
        return;
    case H::Job:
        Job(s);
        return;
    case H::End:
        JobEnd();
        return;
    case H::Held:
        Held();
        return;
    case H::Leaving:
        g_heldOk = g_heldOk || Seen("held-ok");
        Late("the guest never left after its second model", kPrintBoundMs);
        return;
    case H::Alone:
        AloneAfter();
        return;
    case H::AlonePrint:
        AlonePrint(s);
        return;
    case H::Rejoin:
        if (!PDD::HostMayStart(s)) {
            Late("the guest never came back", kJoinBoundMs);
            return;
        }
        SayObjects("abc", kPrintKeys);
        HGo(H::Done);
        return;
    case H::Edit:
        if (!Seen("off-ok")) {
            Late("the guest never said its off leg was done");
            return;
        }
        if (WriteLamp(g_root, "a", kEditedLamp)) HGo(H::Press);
        return;
    case H::Done: {
        const Arm arm = ArmOf();
        const char* const done = arm == Arm::Print ? "done kept" : arm == Arm::Join ? "done join" : arm == Arm::Off ? "done off" : "done bad";
        if (Seen(done))
            Pass(arm == Arm::Print  ? "a box, the model while it printed, the product a model; landed in the hand and in flight "
                                      "with the host's hulls alone; the guest came back with no byte asked; with no guest, before any joined "
                                      "and through a whole print after the last left, no model folder was read"
                 : arm == Arm::Join ? "the window listed pictures and models, the running job's mirror showed its model, and "
                                      "models yes and pictures no held over a reopen"
                 : arm == Arm::Off  ? "off showed boxes, all showed models, the edited lamp printed a second lamp"
                                    : "six forged files were each refused by their rule, boxes stayed, and no frame of their "
                                      "reading was over both 100 ms and twice the worst before");
        else Late("the guest never said it was done", kPrintBoundMs);
        return;
    }
    }
}

bool HostGuestLeft() {
    // A guest that leaves before it stood in the world is the runner's boot relaunch: what stands is kept for the next.
    if (g_h == H::Start || g_h == H::Lone || g_h == H::Guest) return true;
    if (ArmOf() != Arm::Print) return false;
    if (g_h != H::Leaving || !g_heldOk) {
        if (g_h != H::Alone && g_h != H::Rejoin) Invalid("the guest left before its legs were done");
        return true;
    }
    g_foldersBase = PM::FoldersRead();
    g_scopesBase = AF::ScopesOpened();
    for (int i = 0; i < 3; ++i) {
        if (!ReadShape(ActorOfEid(g_obj[i]), g_atLeave[i])) {
            Invalid("the host's object %c could not be read as the guest left", "abc"[i]);
            return true;
        }
    }
    HGo(H::Alone);
    return true;
}

void HostCleanup() { RemoveFixtures(); }

void ResetHost() {
    g_h = H::Start;
    g_root.clear();
    g_printer = 0;
    g_spawnedPrinter = false;
    g_askedOn.Reset();
    g_watched.Reset();
    g_job = 0;
    g_heldOk = false;
    for (uint32_t& o : g_obj) o = 0;
    g_foldersBase = g_scopesBase = 0;
    g_loneEid = 0;
    g_aloneJob = false;
    g_saidJob = g_saidSample = 0;
    g_ticks = 0;
}

}  // namespace coop::dev::printer_model_drill::detail
