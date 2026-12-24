// coop/props/printer_job_client.cpp -- what a client's printer does: its player's press is an ask the host answers, its own
// brain is parked, and the host's job is a mirror it draws from the host's samples. See coop/props/printer_sync.h.
//
// A client's printer copy never runs a print of its own: its ReceiveTick body is refused for the session, so the one author
// of a print is the host (doctrine step 4; a second copy running the job would be a second author, and its object destroyed
// after birth a compensating machine). The mirror builds what is printed with the game's own selectMesh and print from a
// folder that holds the model (this player's own when it is the host's, else the host's file written out), else a box of the
// host's bounds, and builds it again when that standing moves. Beyond that it only writes the state of the job into the
// printer's own components: the reveal into every section material's `alpha`, the height, the head and the mover.

#include "coop/props/printer_sync.h"

#include "coop/element/registry.h"
#include "coop/net/session.h"
#include "coop/notice/hint_feed.h"
#include "coop/props/printer_models.h"
#include "l10n/l10n.h"
#include "printer_internal.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/component_calls.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/devices/asset_folder_scope.h"
#include "ue_wrap/engine/engine_component.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>
#include <unordered_map>
#include <vector>

namespace coop::printer_sync {
using namespace detail;

namespace {

namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace AF = ue_wrap::asset_folder_scope;
namespace N  = coop::net;
namespace PM = coop::printer_models;
namespace sg = ue_wrap::script_gate;
using coop::element::ElementId;
using ue_wrap::FVector;

// A mirror eases from one sample to the next over the host's known sample period (kSampleMs), and lets that run on to
// kMaxAlpha of it when a sample is late, so a late one extends the motion instead of stopping it: MTA's interpolator for a
// remote vehicle, CClientVehicle::UpdateTargetPosition (CClientVehicle.cpp:3867-3900, alpha clamped to 1.5), which is also
// given the stream's own period as its delay (CNetAPI.h:24). Past it the mirror holds.
constexpr double kMaxAlpha = 1.5;

double NowMs() {
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

// ---- a client's press -----------------------------------------------------------------------------------------
//
// E opens the printer's own screen on a client, listing this player's folder. A click on a model is the game's
// selectMesh and its print button the game's print: neither runs on this copy. The model is remembered at the first and
// asked of the host at the second, which answers every ask once (PrintReply) and shows its words as the game's hint.
// One ask at a time: a press while an ask awaits its reply shows `busy` (the host's `busy` is the same word for a slot's
// running job). The pending ask ends with its reply, or with the job it started arriving (PrinterJob for that printer), or
// with the session.

std::unordered_map<uint32_t, std::wstring> g_picked;  // a printer's element id -> the model its player chose last
uint32_t g_askPrinter = 0;                            // the printer an ask awaits the host's reply for, 0 for none
uint64_t g_asksSent = 0, g_repliesHeard = 0;
uint8_t g_lastReason = 0;  // the drill's read of the last reply
bool g_lastHint = false;   // the last reply's hint was told to the hint feed

constexpr uint8_t kHintNotify = 0, kHintRefusal = 1;  // enum_notifyType, as the kerfur commands' refusals use it

const char* ReplyLine(uint8_t reason) {
    switch (reason) {
    case N::kPrintReplyPrinting:        return l10n::T("The host is printing your model.");
    case N::kPrintReplyNodeRefused:     return l10n::T("The host has not allowed you to use the printer");
    case N::kPrintReplyHostLacksModel:  return l10n::T("The host does not have that model.");
    case N::kPrintReplyBusy:            return l10n::T("Your last print is still running.");
    case N::kPrintReplyOutOfReach:      return l10n::T("You are too far from the printer.");
    case N::kPrintReplyPrinterActive:   return l10n::T("The printer is already printing.");
    case N::kPrintReplyNoModel:         return l10n::T("That is not a model the host can print.");
    case N::kPrintReplyNoPrinter:       return l10n::T("The host does not know that printer.");
    }
    return nullptr;
}

bool ShowHint(uint8_t reason) {
    const char* const line = ReplyLine(reason);
    if (!line) return false;
    coop::hint_feed::Style style;
    style.level = reason == N::kPrintReplyPrinting ? kHintNotify : kHintRefusal;
    return coop::hint_feed::Say(line, coop::hint_feed::Kind::Refusal, style);
}

// ---- the mirror of the host's job -----------------------------------------------------------------------------

struct Sample {
    float s = 0.f, hz = 0.f, hx = 0.f, hy = 0.f, my = 0.f;
};
Sample Lerp(const Sample& a, const Sample& b, float t) {
    auto l = [t](float x, float y) { return x + (y - x) * t; };
    return Sample{l(a.s, b.s), l(a.hz, b.hz), l(a.hx, b.hx), l(a.hy, b.hy), l(a.my, b.my)};
}

bool SameSample(const Sample& a, const Sample& b) {
    return a.s == b.s && a.hz == b.hz && a.hx == b.hx && a.hy == b.hy && a.my == b.my;
}

struct Mirror {
    void* printer = nullptr;
    int32_t idx = -1;
    uint32_t eid = 0;
    uint16_t job = 0;
    N::PrinterJobPayload state{};  // the host's message: what the printing mesh is built from, again if the standing moves
    std::wstring name;
    Shown shown = Shown::Box;
    std::filesystem::path root;    // Shown::Host: the asset folder it was built from
    bool due = false;              // the model's standing may have moved
    std::vector<void*> mids;   // the section materials the reveal is written into
    // The printer's own components the state is written into, found once at the job's start: they live as long as the
    // printer does (its slot is checked each tick), so no per-frame property walk finds them again.
    void* h = nullptr;
    void* head = nullptr;
    void* mover = nullptr;
    void* loop = nullptr;
    bool seeded = false;       // a state was applied: the seed, or the first sample
    bool seqKnown = false;     // a sample was taken: later ones are judged against its number
    uint16_t seq = 0;
    Sample from, cur, to, applied;
    bool wasApplied = false;   // `applied` is what the components hold
    double t0 = 0.0;           // when the segment from `from` to `to` began
    float pitch = -1.f;
    bool ending = false;       // the host ended the job, and its object's outcome is not known here yet
    uint32_t product = 0;
};
std::unordered_map<uint32_t, Mirror> g_mirrors;  // by the printer's element id
// What became of each printed object a PrintedState named while a mirror ran: true when its object is bound here, false when
// this client refused it. The host sends an object's state BEFORE its printer's job end, both on the ordered Default lane, so a
// mirror's end finds the outcome already here; a job end that comes first waits for it instead. Cleared whenever no mirror is
// left, and at the session's end.
std::unordered_map<uint32_t, bool> g_outcomes;
bool g_mirrorsDue = false;  // some mirror is to be looked at again
uint64_t g_jobsMirrored = 0, g_samplesApplied = 0;

// The samples taken, for the printer drill to compare against the host's at the same number: a ring of the newest.
struct SampleRec {
    uint16_t job = 0, seq = 0;
    float s = 0.f;
};
constexpr uint32_t kRing = 1024;
SampleRec g_ring[kRing];
uint64_t g_ringN = 0;

void* Comp(void* printer, const wchar_t* name) { return Get<void*>(printer, name, nullptr); }

void BindComponents(Mirror& m) {
    m.h = Comp(m.printer, L"h");
    m.head = Comp(m.printer, L"head");
    m.mover = Comp(m.printer, L"printer_prot2_mover_Y");
    m.loop = Comp(m.printer, L"loop");
}

// The material parameter of the reveal, as an FName made once (a made-again name is two reflected calls).
const R::FName& AlphaName() {
    static const R::FName name = ue_wrap::fname_utils::StringToFName(L"alpha");
    return name;
}

// The reveal: written once per sample taken (a sample moves it by about a millimetre), not per frame.
void Reveal(Mirror& m, float s) {
    for (void* mid : m.mids) E::SetScalarParameterValue(mid, AlphaName(), s);
}

// The height, the head and the mover, written per frame while the state moves; a state the components already hold writes
// nothing.
void Apply(Mirror& m, const Sample& v) {
    if (m.wasApplied && SameSample(m.applied, v)) return;
    E::SetComponentRelativeLocation(m.h, FVector{0.f, 0.f, v.hz});
    E::SetComponentRelativeLocation(m.head, FVector{v.hx, v.hy, E::GetComponentRelativeLocation(m.head).Z});
    E::SetComponentRelativeLocation(m.mover, FVector{0.f, v.my, v.hz});
    m.applied = v;
    m.wasApplied = true;
}

// The loop sound's pitch as the game derives it: the sound emitter trails the head with VInterpTo at rate 25, so at the
// head's speed it lags speed/25 behind, and the pitch is Lerp(0.5, 1, clamp(lag / 5, 0, 1)^2).
void SetPitch(Mirror& m, float speedCmPerSec) {
    const float x = std::clamp(speedCmPerSec / 25.f / 5.f, 0.f, 1.f);
    const float pitch = 0.5f + 0.5f * x * x;
    if (std::fabs(pitch - m.pitch) < 0.02f) return;
    m.pitch = pitch;
    ue_wrap::component_calls::SetPitchMultiplier(m.loop, pitch);
}

// The sound stopped, the printer's own state left as an idle printer's, the printing mesh cleared.
void ClearMirror(Mirror& m) {
    if (!R::IsLiveByIndex(m.printer, m.idx)) return;
    if (m.loop) ue_wrap::component_calls::CallParamlessNamed(m.loop, L"Deactivate");
    Put<uint8_t>(m.printer, L"active", 0);
    Put<uint8_t>(m.printer, L"canPrint", 0);
    if (void* const mesh = Comp(m.printer, L"mesh")) CallNoArgs(mesh, L"ClearAllMeshSections");
}

void EndMirror(Mirror& m) {
    ClearMirror(m);
    UE_LOGI("printer_sync: printer eid=%u's mirror of job %u ended (%llu sample(s) applied in all)", m.eid,
            static_cast<unsigned>(m.job), static_cast<unsigned long long>(g_samplesApplied));
}

// A row of the stream for a mirror: the sample it eases towards. The first row a mirror takes sets its number; a later
// one is taken when its number is ahead of the last.
void Take(Mirror& m, const N::PrinterProgressRow& r, double now) {
    if (m.seqKnown && static_cast<int16_t>(static_cast<uint16_t>(r.seq - m.seq)) <= 0) return;  // older or the same
    const Sample next{r.s, r.hz, r.headX, r.headY, r.moverY};
    if (!m.seeded) {
        m.from = m.cur = m.to = next;
        m.seeded = true;
    } else {
        m.from = m.cur;
        m.to = next;
    }
    const float dx = m.to.hx - m.from.hx, dy = m.to.hy - m.from.hy;
    SetPitch(m, std::sqrt(dx * dx + dy * dy) / static_cast<float>(kSampleMs / 1000.0));
    Reveal(m, next.s);
    m.seq = r.seq;
    m.seqKnown = true;
    m.t0 = now;
    g_ring[g_ringN++ % kRing] = SampleRec{m.job, r.seq, r.s};
    ++g_samplesApplied;
}

// The printing mesh of a mirror built as `w` says, on a printer cleared of what stood there, then the newest sample: the
// game's own selectMesh and print (both return at once on an `active` printer) from a folder that holds the model, else a
// box of the host's bounds in the print material. A mirror whose job has ended stays silent.
void BuildMirror(Mirror& m, const Want& w) {
    const N::PrinterJobPayload& p = m.state;
    void* const printer = m.printer;
    ClearMirror(m);
    m.mids.clear();
    m.pitch = -1.f;
    m.wasApplied = false;
    m.shown = Shown::Box;
    m.root.clear();
    bool sel = false, ran = false;
    if (w.shown != Shown::Box) {
        const char* const why = LoadShown(p.hash, m.name, w, [&] {
            // selectMesh leaves the model on the printer screen, whose button writes its properties.cfg: held after a
            // host's model, the game's own behaviour again once a model of the player's own stands there.
            const bool held = AF::HoldScreenConfig(w.shown == Shown::Host);
            sel = SelectMesh(printer, m.name);
            ran = sel && CallNoArgs(printer, L"print");
            if (const int32_t off = Off(printer, L"dynmats"); off >= 0 && Get<uint8_t>(printer, L"active", 0)) {
                const auto* arr =
                    reinterpret_cast<const ue_wrap::field_io::TArrayView*>(static_cast<const char*>(printer) + off);
                for (int32_t i = 0; arr->data && i < arr->num; ++i)
                    m.mids.push_back(reinterpret_cast<void* const*>(arr->data)[i]);
            }
            if (w.shown == Shown::Own && m.mids.empty()) AF::HoldScreenConfig(held);  // the screen may keep the last
            return !m.mids.empty();  // the game may refuse a model, as the Custom Content rule or a file may make it
        });
        if (why) {
            UE_LOGW("printer_sync: '%ls' on printer eid=%u %s -- a box stands in, and the model is not tried again this "
                    "session", m.name.c_str(), m.eid, why);
            ClearMirror(m);
            m.mids.clear();
        } else {
            m.shown = w.shown;
            m.root = w.root;
        }
    }
    bool boxed = false;
    if (m.shown == Shown::Box) {
        void* const mesh = Comp(printer, L"mesh");
        const FVector centre{static_cast<float>(p.centre[0]), static_cast<float>(p.centre[1]), static_cast<float>(p.centre[2])};
        const FVector half{static_cast<float>(p.half[0]), static_cast<float>(p.half[1]), static_cast<float>(p.half[2])};
        const ue_wrap::FLinearColor colour{p.colour[0] / 255.f, p.colour[1] / 255.f, p.colour[2] / 255.f, p.colour[3] / 255.f};
        void* mid = nullptr;
        E::SetComponentRelativeLocation(mesh, FVector{p.meshLoc[0], p.meshLoc[1], p.meshLoc[2]});
        if (BuildStandIn(mesh, centre, half, false, colour, &mid)) {
            boxed = true;
            if (mid) {
                E::SetVectorParameterValue(mid, L"offset", ue_wrap::FLinearColor{p.offset[0], p.offset[1], p.offset[2], 0.f});
                E::SetScalarParameterValue(mid, AlphaName(), 0.f);
                m.mids.push_back(mid);
            }
            Put<uint8_t>(printer, L"active", 1);
            if (m.loop && !m.ending) ue_wrap::component_calls::Activate(m.loop, false);
        }
    }
    if (m.ending && m.loop) ue_wrap::component_calls::CallParamlessNamed(m.loop, L"Deactivate");
    if (m.seeded) {
        Reveal(m, m.to.s);
        Apply(m, m.cur);
    }
    UE_LOGI("printer_sync: the host's job %u on printer eid=%u of '%ls' (hash %016llx): %s; selected %d, print ran %d, "
            "%zu section material(s)%s",
            static_cast<unsigned>(m.job), m.eid, m.name.c_str(), static_cast<unsigned long long>(p.hash),
            m.shown == Shown::Own    ? "built from this player's own model"
            : m.shown == Shown::Host ? "built from the host's file"
            : boxed                  ? "a box of the host's bounds"
                                     : "nothing built",
            sel ? 1 : 0, ran ? 1 : 0, m.mids.size(), m.seeded ? ", at the host's state" : "");
}

}  // namespace

namespace detail {

// selectMesh on a client: the model is remembered for the printer and the call cancelled. A printer with no element id yet
// (the join, before the snapshot binds it) cannot be asked of the host and its own copy never runs a print: the click is
// cancelled and says so, like every press.
sg::Verdict OnSelectPre(const sg::Call& c) {
    if (!IsClient() || !c.object || g_ours) return sg::Verdict::Run;
    const ElementId eid = EidOf(c.object);
    if (eid == coop::element::kInvalidId) {
        ShowHint(N::kPrintReplyNoPrinter);
        return sg::Verdict::Cancel;
    }
    const int32_t off = c.locals ? R::FindParamOffset(c.function, L"meshName") : -1;
    if (off < 0) {
        UE_LOGW("printer_sync: selectMesh has no meshName parameter here -- this client's choice is not remembered");
        return sg::Verdict::Run;
    }
    g_picked[static_cast<uint32_t>(eid)] = ue_wrap::field_io::ReadFStringAt(c.locals, off);
    return sg::Verdict::Cancel;
}

// print on a client: asked of the host with the remembered model, and cancelled on this copy. No model remembered (the
// game's own print one second after begin play, or a click on the button with nothing chosen) asks nothing. A printer with
// no element id asks nothing either, and its own print never runs: the park covers every route, so a client's printer copy
// is never a second author. (Said by the select click, which is always a player's act; the begin-play print is not.)
sg::Verdict OnPrintPre(const sg::Call& c) {
    if (!IsClient() || !c.object || g_ours) return sg::Verdict::Run;
    const ElementId eid = EidOf(c.object);
    if (eid == coop::element::kInvalidId) return sg::Verdict::Cancel;
    const auto it = g_picked.find(static_cast<uint32_t>(eid));
    if (it == g_picked.end() || it->second.empty()) return sg::Verdict::Cancel;
    if (g_askPrinter) {
        ShowHint(N::kPrintReplyBusy);
        return sg::Verdict::Cancel;
    }
    N::PrintAskPayload p{};
    p.printerEid = static_cast<uint32_t>(eid);
    p.nameLen = PutText(p.name, PM::ToUtf8(it->second));
    N::Session* const s = Live();
    if (s && s->SendReliable(N::ReliableKind::PrintAsk, &p, sizeof(p))) {
        g_askPrinter = p.printerEid;
        ++g_asksSent;
        UE_LOGI("printer_sync: this client's print of '%ls' on eid=%u asked of the host", it->second.c_str(), p.printerEid);
    } else {
        UE_LOGW("printer_sync: this client's print of '%ls' on eid=%u could not be sent", it->second.c_str(), p.printerEid);
    }
    return sg::Verdict::Cancel;
}

// finish fast-forwards a print: on a client there is no print of its own to finish.
sg::Verdict OnFinishPre(const sg::Call& c) {
    if (!IsClient() || !c.object || g_ours) return sg::Verdict::Run;
    return sg::Verdict::Cancel;
}

// The printer's brain, parked on a client: its tick moves the head, spawns the object and counts the print, all of which
// the host's job says.
sg::Verdict OnTickPre(const sg::Call& c) {
    return (IsClient() && c.object) ? sg::Verdict::Cancel : sg::Verdict::Run;
}

// The outcome of a PrintedState for printed object `eid`: bound here, or refused (the client could not make it, or it names
// another class). Reached from printed_object_client. A mirror whose job ended and waits for this object ends now; a mirror
// still running has not named its object yet (the job end does), so the outcome is kept for it. A PrintedState the receive
// boundary drops before it gets there settles nothing, and the mirror then ends at the printer's next PrinterJob (OnJob), its
// death or the session's end.
void NoteProductSettled(uint32_t eid, bool bound) {
    if (g_mirrors.empty()) return;
    for (auto it = g_mirrors.begin(); it != g_mirrors.end(); ++it) {
        if (it->second.ending && it->second.product == eid) {
            EndMirror(it->second);
            g_mirrors.erase(it);
            return;
        }
    }
    g_outcomes[eid] = bound;
}

void ClientJobTick() {
    N::Session* const s = Live();
    if (!s || s->role() != N::Role::Client) return;
    static std::vector<N::PrinterProgressRow> rows;  // kept: the take swaps buffers, so a steady stream allocates nothing
    // The rows are taken whether or not a mirror runs: a mirror is built from PrinterJob, which carries the state, so a row
    // for a printer with no mirror is dropped here, not held.
    const bool taken = s->TakeHostPrinterProgress(rows);
    if (g_mirrors.empty()) {
        g_outcomes.clear();
        return;
    }
    const double now = NowMs();
    if (taken) {
        for (const N::PrinterProgressRow& r : rows) {
            const auto it = g_mirrors.find(r.printerEid);
            // A printer destroyed this frame is pruned below; its components are not written first.
            if (it != g_mirrors.end() && it->second.job == r.job && R::IsLiveByIndex(it->second.printer, it->second.idx))
                Take(it->second, r, now);
        }
    }
    for (auto it = g_mirrors.begin(); it != g_mirrors.end();) {
        Mirror& m = it->second;
        if (!R::IsLiveByIndex(m.printer, m.idx)) {
            it = g_mirrors.erase(it);
            continue;
        }
        if (m.seeded && !m.ending) {
            const float a = static_cast<float>(std::clamp((now - m.t0) / kSampleMs, 0.0, kMaxAlpha));
            m.cur = Lerp(m.from, m.to, a);
            Apply(m, m.cur);
        }
        ++it;
    }
}

void MarkMirrors(uint64_t hash, const std::wstring& name) {
    for (auto& [eid, m] : g_mirrors)
        if (m.state.hash == hash && m.name == name) m.due = g_mirrorsDue = true;
}

bool MirrorsDue() { return g_mirrorsDue; }

bool RebuildDueMirror() {
    if (!g_mirrorsDue) return false;
    for (auto& [eid, m] : g_mirrors) {
        if (!m.due) continue;
        m.due = false;
        if (!R::IsLiveByIndex(m.printer, m.idx)) continue;
        const Want w = WantOf(m.state.hash, m.name);
        if (w.shown == m.shown && w.root == m.root) continue;
        BuildMirror(m, w);
        return true;  // the others stay due
    }
    g_mirrorsDue = false;
    return false;
}

void ResetClientJobs() {
    UE_LOGI("printer_sync: client jobs at session end (asks sent %llu answered %llu; jobs mirrored %llu, samples applied %llu)",
            static_cast<unsigned long long>(g_asksSent), static_cast<unsigned long long>(g_repliesHeard),
            static_cast<unsigned long long>(g_jobsMirrored), static_cast<unsigned long long>(g_samplesApplied));
    for (auto& [eid, m] : g_mirrors) EndMirror(m);
    g_mirrors.clear();
    g_outcomes.clear();
    g_mirrorsDue = false;
    AF::HoldScreenConfig(false);
    g_picked.clear();
    g_askPrinter = 0;
    g_asksSent = g_repliesHeard = g_jobsMirrored = g_samplesApplied = 0;
    g_ringN = 0;
    g_lastReason = 0;
    g_lastHint = false;
}

}  // namespace detail

void OnReply(const coop::net::PrintReplyPayload& p) {
    if (!IsClient()) return;
    g_askPrinter = 0;
    ++g_repliesHeard;
    const bool told = ShowHint(p.reason);
    g_lastReason = p.reason;
    g_lastHint = told;
    UE_LOGI("printer_sync: the host answered this client's print on eid=%u: %u (hint %s)", p.printerEid,
            static_cast<unsigned>(p.reason), told ? "told" : "not told");
}

// The host's job, from its start or as a joiner's seed: this copy of the printer builds what is printed, as its model
// stands here, and then follows the host's samples.
void OnJob(const coop::net::PrinterJobPayload& p) {
    if (!IsClient()) return;
    void* const printer = ActorOf(p.printerEid);
    if (!printer || !IsPrinter(printer)) {
        UE_LOGW("printer_sync: the host's job %u names printer eid=%u, which is not a printer here -- not mirrored",
                static_cast<unsigned>(p.job), p.printerEid);
        return;
    }
    if (const auto old = g_mirrors.find(p.printerEid); old != g_mirrors.end()) {
        // The next PrinterJob for a printer ends a mirror still waiting on its last job's object.
        EndMirror(old->second);
        g_mirrors.erase(old);
    }
    if (g_askPrinter == p.printerEid) g_askPrinter = 0;  // the ask this client had out for this printer has its job
    Mirror m;
    m.printer = printer;
    m.idx = R::InternalIndexOf(printer);
    m.eid = p.printerEid;
    m.job = p.job;
    m.state = p;
    m.name = TextOf(p.name, p.nameLen, N::kPrintNameMax);
    BindComponents(m);
    if (p.flags & N::kPrinterJobResumed) {
        m.from = m.cur = m.to = Sample{p.s, p.hz, p.headX, p.headY, p.moverY};
        m.seeded = true;
        m.t0 = NowMs();
    }
    NoteStanding(p.hash, m.name);
    MarkMirrors(p.hash, m.name);
    BuildMirror(m, WantOf(p.hash, m.name));
    ++g_jobsMirrored;
    g_mirrors[p.printerEid] = std::move(m);
}

// The host's job is over: the mirror ends once the object it printed is settled here, so the model never blinks out. The
// object's PrintedState arrives before this message, so its outcome is usually known and the mirror ends at once.
void OnJobEnd(const coop::net::PrinterJobEndPayload& p) {
    if (!IsClient()) return;
    const auto it = g_mirrors.find(p.printerEid);
    if (it == g_mirrors.end() || it->second.job != p.job) return;
    Mirror& m = it->second;
    const auto outcome = g_outcomes.find(p.productEid);
    const bool known = outcome != g_outcomes.end();
    if (known) g_outcomes.erase(outcome);
    if (p.reason != N::kPrinterJobDone || p.productEid == 0 || known || ActorOf(p.productEid)) {
        EndMirror(m);
        g_mirrors.erase(it);
        return;
    }
    // The job is over, so its sound is: only the printing model is held until the object's PrintedState settles here.
    if (m.loop && R::IsLiveByIndex(m.printer, m.idx)) ue_wrap::component_calls::CallParamlessNamed(m.loop, L"Deactivate");
    m.ending = true;
    m.product = p.productEid;
}

namespace dev {

bool Mirror(MirrorView& out) {
    if (g_mirrors.empty()) return false;
    const auto& m = g_mirrors.begin()->second;
    out = MirrorView{m.eid, m.job, m.shown != Shown::Box, m.ending, m.seqKnown, m.seq, m.to.s, false, 0.f};
    if (!m.mids.empty())
        out.drawnRead = E::GetScalarParameterValue(m.mids.front(), AlphaName(), out.drawn);
    return true;
}

bool SampleNear(uint16_t job, uint16_t seq, int tol, uint16_t& gotSeq, float& s) {
    bool found = false;
    int best = tol + 1;
    const uint64_t n = g_ringN < kRing ? g_ringN : kRing;
    for (uint64_t i = 0; i < n; ++i) {
        const SampleRec& r = g_ring[i];
        if (r.job != job) continue;
        const int apart = std::abs(static_cast<int16_t>(static_cast<uint16_t>(r.seq - seq)));
        if (apart < best) {
            best = apart;
            gotSeq = r.seq;
            s = r.s;
            found = true;
        }
    }
    return found;
}

bool NewestSample(uint16_t& job, uint16_t& seq) {
    if (!g_ringN) return false;
    const SampleRec& r = g_ring[(g_ringN - 1) % kRing];
    job = r.job;
    seq = r.seq;
    return true;
}

ReplyView Replies() { return ReplyView{g_asksSent, g_repliesHeard, g_lastReason, g_lastHint}; }

}  // namespace dev

}  // namespace coop::printer_sync
