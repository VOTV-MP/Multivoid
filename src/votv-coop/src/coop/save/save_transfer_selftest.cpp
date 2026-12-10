// coop/save/save_transfer_selftest.cpp -- see coop/save/save_transfer_selftest.h. The Save type's sink is driven
// directly, the way the bulk receiver drives it, through the cases no honest join produces: a refused first Save, a
// refused second one beside an admitted first, an empty stream, a failed slot write, a stale result, a stream that ends
// because the link did. Each scenario starts from a freshly armed client and leaves it Idle.

#include "coop/save/save_transfer_selftest.h"

#include "save_receive.h"  // co-located

#include "ue_wrap/core/log.h"

#include <cstring>
#include <memory>
#include <mutex>

namespace coop::save_transfer {
namespace {

namespace B = coop::net::bulk;
using Capture = ue_wrap::log::Capture;

struct Checker {
    int pass = 0;
    int total = 0;
    void operator()(bool ok, const char* what) {
        ++total;
        if (ok) {
            ++pass;
            return;
        }
        ue_wrap::log::WriteUncaptured(ue_wrap::log::Level::Error, "save_transfer selftest FAIL: %s", what);
    }
};

// A Save stream's ref: the id names it; `mode` is the Begin's game mode byte (a story is 0; an ordinal past the enum
// is no mode).
B::StreamRef RefOf(uint32_t id, uint8_t mode = 0) {
    B::StreamRef ref;
    ref.slot = 0;
    ref.connection = 7;
    ref.id = id;
    ref.type = B::kTypeSave;
    SaveMeta m{};
    m.gameMode = mode;
    std::memcpy(ref.meta, &m, sizeof(m));
    return ref;
}

constexpr uint8_t kNoSuchMode = 0xFF;

void TestFirstSaveRefused(Checker& check) {
    B::Sink& sink = SaveSink();
    ClientArm();
    const B::StreamRef bad = RefOf(1, kNoSuchMode);
    check(sink.AdmitBegin(bad) == B::Reason::SinkRefused, "a Begin whose mode names no game mode is refused");
    check(GetClientState() == ClientState::WaitingBegin, "a refusal changes no state by itself");
    sink.Aborted(bad, B::Reason::SinkRefused, nullptr);
    check(GetClientState() == ClientState::Failed, "a refused first Save fails the join");
    ResetClientState();
    const B::StreamRef unarmed = RefOf(2);
    check(sink.AdmitBegin(unarmed) == B::Reason::SinkRefused, "a client that asked for no world refuses a Begin");
    sink.Aborted(unarmed, B::Reason::SinkRefused, nullptr);
    check(GetClientState() == ClientState::Idle, "a refusal at an unarmed client leaves it Idle");
}

void TestSecondSaveRefused(Checker& check, Capture& held) {
    B::Sink& sink = SaveSink();
    ClientArm();
    const B::StreamRef first = RefOf(1), second = RefOf(2);
    check(sink.AdmitBegin(first) == B::kAdmitted && GetClientState() == ClientState::Receiving,
          "the first Save is admitted and the client is Receiving");
    check(sink.AdmitBegin(second) == B::Reason::SinkRefused, "a second Begin in the same arm is refused");
    sink.Aborted(second, B::Reason::SinkRefused, nullptr);
    check(GetClientState() == ClientState::Receiving, "a refused second Save leaves the first's state untouched");
    // The second's refusal must not be named as the first's failure.
    held.Clear();
    sink.Aborted(first, B::Reason::SinkRefused, nullptr);
    check(GetClientState() == ClientState::Failed, "the admitted first Save, aborted, fails the join");
    check(!held.Holds("a second Begin"), "the first Save's failure does not blame the refused second Begin");
    ResetClientState();
}

// A flood of refused Begins costs the sink a lock and a compare: no line and no state change beyond the one the first
// refusal of an arm owes (the join's failure, once).
void TestRefusalsAreQuiet(Checker& check, Capture& held) {
    B::Sink& sink = SaveSink();
    const B::StreamRef unarmed = RefOf(11);
    held.Clear();
    check(sink.AdmitBegin(unarmed) == B::Reason::SinkRefused, "a client that asked for no world refuses a Begin");
    sink.Aborted(unarmed, B::Reason::SinkRefused, nullptr);
    check(held.Count(ue_wrap::log::Level::Warn) == 0 && held.Count(ue_wrap::log::Level::Error) == 0 &&
              GetClientState() == ClientState::Idle,
          "a refused Begin at an unarmed client says nothing and changes nothing");
    ClientArm();
    const B::StreamRef first = RefOf(12, kNoSuchMode), second = RefOf(13, kNoSuchMode);
    check(sink.AdmitBegin(first) == B::Reason::SinkRefused && sink.AdmitBegin(second) == B::Reason::SinkRefused,
          "two Begins that name no game mode are refused");
    held.Clear();
    sink.Aborted(first, B::Reason::SinkRefused, nullptr);
    check(GetClientState() == ClientState::Failed && held.Count(ue_wrap::log::Level::Error) == 1,
          "the arm's first refused Save fails the join with one line");
    sink.Aborted(second, B::Reason::SinkRefused, nullptr);
    check(held.Count(ue_wrap::log::Level::Error) == 1 && held.Count(ue_wrap::log::Level::Warn) == 0,
          "a later refused Save says nothing");
    ResetClientState();
}

void TestEmptyStream(Checker& check) {
    B::Sink& sink = SaveSink();
    ClientArm();
    const B::StreamRef ref = RefOf(1, 3);
    check(sink.AdmitBegin(ref) == B::kAdmitted, "the empty stream's Begin is admitted");
    B::Result result = sink.Validate(ref, B::Bytes());
    check(result.ok, "an empty stream validates");
    check(sink.Apply(ref, result) && GetClientState() == ClientState::NoSaveAvailable,
          "an empty stream applies as no save available");
    check(ReceivedGameMode() == 3, "the empty stream still carries the host's mode");
    ResetClientState();
}

void TestSlotWriteFails(Checker& check) {
    B::Sink& sink = SaveSink();
    ClientArm();
    const B::StreamRef ref = RefOf(1);
    check(sink.AdmitBegin(ref) == B::kAdmitted, "the stream's Begin is admitted");
    // A staged file that is not there: the commit that moves it into the slot fails.
    auto r = std::make_shared<SaveResult>();
    r->totalBytes = 10;
    r->stage = std::filesystem::path(L"zcoop_selftest_missing.stage");
    B::Result result{true, r};
    check(!sink.Apply(ref, result), "an Apply whose slot write fails reports the failed step");
    check(GetClientState() == ClientState::Failed, "a failed slot write fails the join");
    ResetClientState();
}

void TestStaleAndLeaving(Checker& check) {
    B::Sink& sink = SaveSink();
    ClientArm();
    const B::StreamRef admitted = RefOf(1), stranger = RefOf(2);
    check(sink.AdmitBegin(admitted) == B::kAdmitted, "the stream's Begin is admitted");
    auto r = std::make_shared<SaveResult>();
    r->empty = true;
    B::Result stale{true, r};
    check(!sink.Apply(stranger, stale) && GetClientState() == ClientState::Receiving,
          "a result of a stream the arm never admitted fails its step and leaves the arm's state");
    sink.Aborted(admitted, B::Reason::Leaving, nullptr);
    check(GetClientState() == ClientState::Receiving,
          "a stream ended by the link or the session leaves the state for the close notice");
    ResetClientState();
}

}  // namespace

namespace {

bool RunSelftestBody() {
    Checker check;
    {
        Capture held;
        auto scenario = [&](const char* name, auto run) {
            held.Clear();
            const int failedBefore = check.total - check.pass;
            run();
            if (check.total - check.pass != failedBefore) held.PrintHeld(name);
        };
        scenario("save_transfer selftest: first Save refused", [&] { TestFirstSaveRefused(check); });
        scenario("save_transfer selftest: second Save refused", [&] { TestSecondSaveRefused(check, held); });
        scenario("save_transfer selftest: refusals are quiet", [&] { TestRefusalsAreQuiet(check, held); });
        scenario("save_transfer selftest: empty stream", [&] { TestEmptyStream(check); });
        scenario("save_transfer selftest: slot write fails", [&] { TestSlotWriteFails(check); });
        scenario("save_transfer selftest: stale result and leaving", [&] { TestStaleAndLeaving(check); });
    }
    if (check.pass == check.total) {
        UE_LOGI("save_transfer selftest: ALL PASS (%d checks)", check.total);
        return true;
    }
    UE_LOGE("save_transfer selftest FAIL: %d of %d checks passed", check.pass, check.total);
    return false;
}

}  // namespace

// Once per process: the client state it drives is reset after every scenario.
bool RunSelftest() {
    static std::once_flag ran;
    static bool verdict = false;
    std::call_once(ran, [] { verdict = RunSelftestBody(); });
    return verdict;
}

}  // namespace coop::save_transfer
