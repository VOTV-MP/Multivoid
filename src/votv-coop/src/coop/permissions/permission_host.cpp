// coop/permissions/permission_host.cpp -- see coop/permissions/permission_host.h.

#include "coop/permissions/permission_host.h"

#include "coop/moderation/moderation.h"
#include "coop/net/peer_identity.h"
#include "coop/permissions/moderators.h"
#include "coop/permissions/permission_files.h"
#include "coop/permissions/resolution.h"
#include "coop/player_data/data_home.h"

#include "ue_wrap/core/hot_path_guard.h"
#include "ue_wrap/core/log.h"

#include <atomic>
#include <chrono>
#include <ctime>
#include <filesystem>
#include <memory>
#include <mutex>
#include <optional>
#include <utility>

namespace coop::permissions::host {
namespace {

// What OnHostStart builds and the game thread adopts.
struct Published {
    Model model;
    ContextSet subject;
    // The store had a problem: `model` is empty and every check but the console's is refused.
    bool broken = false;
    // The store holds rights that are not this PC's: it was not read, and answers as a broken one.
    bool sealedOut = false;
    // What the server folder's rights are judged by, at every read of this session.
    home_seal::Rule seal;
    // The server folder OnHostStart was given; empty when EnsureHosted failed.
    std::wstring serverDir;
    std::string serverId;
};

// The hand-off slot: the pointer under the mutex, the flag set with release after it.
std::mutex g_handoffMutex;
std::unique_ptr<Published> g_handoff;
std::atomic<bool> g_published{false};

// The game thread's live model. Until a host start publishes one, the empty store answers (the
// `default` group only), so a check is never made over nothing. It is replaced by an adoption, an
// edit or a reload.
Model g_model;
ContextSet g_subject;
bool g_broken = false;
bool g_sealedOut = false;
home_seal::Rule g_seal;
std::wstring g_serverDir;
std::string g_serverId;
std::optional<Checker> g_checker;
// Counted at each replacement of the live model; Revision() hands it out.
uint64_t g_revision = 0;

Checker& LiveChecker() {
    if (g_published.exchange(false, std::memory_order_acq_rel)) {
        std::unique_ptr<Published> adopted;
        {
            std::lock_guard<std::mutex> lock(g_handoffMutex);
            adopted.swap(g_handoff);
        }
        if (adopted) {
            g_model = std::move(adopted->model);
            g_subject = std::move(adopted->subject);
            g_broken = adopted->broken;
            g_sealedOut = adopted->sealedOut;
            g_seal = std::move(adopted->seal);
            g_serverDir = std::move(adopted->serverDir);
            g_serverId = std::move(adopted->serverId);
            g_checker.emplace(g_model);  // its cache belongs to the old model
            ++g_revision;
        }
    }
    if (!g_checker) g_checker.emplace(g_model);
    return *g_checker;
}

// Makes `m` the live model: the checker's cache belongs to the old one, the grants tick re-projects
// at the new revision, and a store that now loads is neither broken nor sealed out.
void ReplaceLive(Model m) {
    g_model = std::move(m);
    g_checker.emplace(g_model);
    ++g_revision;
    g_broken = false;
    g_sealedOut = false;
}

// None of the store is in force.
bool Shut() { return g_broken || g_sealedOut; }

// What a read that found the store sealed out says of it, never the seal's value.
const char* SealedWhy(const std::filesystem::path& serverDir, const home_seal::Rule& seal) {
    return seal.oldCopy ? "an old copy" : home_seal::Word(home_seal::Read(serverDir, seal.mine));
}

// The store's folder under the server folder; the caller has checked that g_serverDir is set.
std::filesystem::path StoreDir() { return std::filesystem::path(g_serverDir) / L"permissions"; }

ApplyResult Refused(std::vector<std::string> lines) {
    UE_LOGI("permissions: refused: %s", ue_wrap::log::Text(lines.front()).c_str());
    ApplyResult out;
    out.outcome = ApplyOutcome::Refused;
    out.replies = std::move(lines);
    return out;
}

// A header line, then the loader's problems as the host answers them.
std::vector<std::string> WithProblems(const char* header, const std::vector<std::string>& problems) {
    std::vector<std::string> lines{header};
    for (std::string& line : ProblemLines(problems)) lines.push_back(std::move(line));
    return lines;
}

}  // namespace

int64_t NowSeconds() { return static_cast<int64_t>(::time(nullptr)); }

std::filesystem::path ActionLogFolder() {
    UE_ASSERT_GAME_THREAD("permission_host::ActionLogFolder");
    if (!coop::moderation::HostedSessionRunning()) return {};
    LiveChecker();  // adopts a pending publish, as Apply does
    if (g_serverDir.empty()) return {};
    return StoreDir();
}

uint64_t Revision() {
    UE_ASSERT_GAME_THREAD("permission_host::Revision");
    LiveChecker();  // adopts a pending publish, as the first check would
    return g_revision;
}

int64_t NextExpiry(const std::string& playerId) {
    UE_ASSERT_GAME_THREAD("permission_host::NextExpiry");
    Checker& checker = LiveChecker();
    if (Shut()) return 0;  // nothing is loaded, so nothing expires
    return checker.Get(playerId, g_subject, NowSeconds())->validUntil;
}

void OnHostStart(const std::wstring& serverDir, std::string serverId) {
    auto fresh = std::make_unique<Published>();
    fresh->serverDir = serverDir;
    fresh->serverId = serverId;
    fresh->subject.Add("server", serverId);
    fresh->subject.Add("mode", "listen");
    if (serverDir.empty()) {
        UE_LOGI("permissions: no server folder this session; only the defaults apply");
    } else {
        const std::filesystem::path server(serverDir), dir = server / L"permissions";
        fresh->seal = coop::data_home::SealRuleOf(
            coop::data_home::ServerUnit(std::wstring(serverId.begin(), serverId.end())));
        bool sealFailed = false;
        const LoadReport report = LoadAtStart(server, fresh->seal, fresh->model, &sealFailed);
        if (sealFailed) UE_LOGW("permissions: the server folder could not be sealed as this PC's");
        for (const std::string& problem : report.problems) UE_LOGW("permissions: %s", ue_wrap::log::Text(problem).c_str());
        if (report.sealedOut) {
            fresh->sealedOut = true;
            UE_LOGW("permissions: the store is sealed out (seal: %s) -- none of it is read, and every command but the "
                    "host's is refused until he answers",
                    SealedWhy(server, fresh->seal));
        } else if (ShouldLoad(report)) {
            UE_LOGI("permissions: loaded %d group(s), %d user(s) from %s", report.groups, report.users,
                    ue_wrap::log::Text(dir.wstring()).c_str());   // the folder's name is the server's id, made from the host's nick
        } else {
            fresh->model = Model();
            fresh->broken = true;
            UE_LOGW("permissions: the store has %d problem(s); none of it is loaded -- every command but the "
                    "host's is refused until it is fixed",
                    static_cast<int>(report.problems.size()));
        }
    }
    {
        std::lock_guard<std::mutex> lock(g_handoffMutex);
        g_handoff = std::move(fresh);
    }
    g_published.store(true, std::memory_order_release);
}

bool Allows(std::string_view playerId, std::string_view node, bool defaultGranted, bool owner) {
    UE_ASSERT_GAME_THREAD("permission_host::Allows");
    Checker& checker = LiveChecker();
    if (Shut()) return owner;  // the console keeps everything; no other caller, default-granted nodes included
    const std::shared_ptr<const Resolved> r = checker.Get(playerId, g_subject, NowSeconds());
    switch (Evaluate(*r, node, owner).value) {
        case Tristate::True: return true;
        case Tristate::False: return false;
        case Tristate::Undefined: break;
    }
    return defaultGranted;
}

bool HoldsExplicitly(std::string_view playerId, std::string_view node) {
    UE_ASSERT_GAME_THREAD("permission_host::HoldsExplicitly");
    Checker& checker = LiveChecker();
    if (Shut()) return false;
    const std::shared_ptr<const Resolved> r = checker.Get(playerId, g_subject, NowSeconds());
    return IsSetExplicitly(*r, node);
}

bool ModeratesOf(std::string_view playerId) {
    UE_ASSERT_GAME_THREAD("permission_host::ModeratesOf");
    Checker& checker = LiveChecker();
    if (Shut()) return false;
    const int64_t now = NowSeconds();
    const std::shared_ptr<const Resolved> his = checker.Get(playerId, g_subject, now);
    const std::shared_ptr<const Resolved> stranger = checker.Get(std::string_view(), g_subject, now);
    return moderators::Moderates(*his, *stranger);
}

rights_view::Lines RightsOf(std::string_view playerId) {
    UE_ASSERT_GAME_THREAD("permission_host::RightsOf");
    LiveChecker();  // adopts a pending publish
    if (Shut()) return {};
    return rights_view::Read(g_model, playerId, g_subject, NowSeconds());
}

ApplyResult Apply(const HolderKey& key, const std::function<bool(Model& copy, std::string* why)>& change,
                  bool callerIsOwner, const std::vector<std::string>& nodes, const Action& action) {
    UE_ASSERT_GAME_THREAD("permission_host::Apply");
    const auto started = std::chrono::steady_clock::now();
    // The microseconds since `started`: the cost of one edit, the whole-store read included.
    const auto spentUs = [&]() {
        return static_cast<long long>(
            std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - started)
                .count());
    };
    ApplyResult out;
    if (!coop::moderation::HostedSessionRunning()) {
        out.outcome = ApplyOutcome::NoSession;
        return out;
    }
    LiveChecker();  // adopts a pending publish: OnHostStart publishes only before the session starts
    if (g_serverDir.empty()) return Refused({"The server folder is not available."});
    const std::filesystem::path dir = StoreDir();

    // The disk is read at every edit, so a hand edit to any file is part of what is planned over
    // and published. Only an edit saved by hand to the SAME holder's file between this read and the
    // write below is lost: the milliseconds of one command, accepted.
    std::vector<HolderText> texts;
    LoadReport read;
    if (auto refusal = ReadForChange(dir, g_seal, &texts, &read); !refusal.empty()) return Refused(std::move(refusal));
    if (!read.problems.empty()) return Refused(WithProblems("The permission files do not load:", read.problems));

    EditPlan plan = PlanEdit(texts, key, change, callerIsOwner, coop::net::peer_identity::LocalGuid(), g_subject,
                             NowSeconds(), nodes);
    switch (plan.result) {
        case EditResult::NoChange:
            // `candidate` is what the disk holds: a hand edit to another file goes live here too.
            ReplaceLive(std::move(plan.candidate));
            UE_LOGI("permissions: no change: %s in %lld us", ue_wrap::log::Text(action.description).c_str(), spentUs());
            out.outcome = ApplyOutcome::NoChange;
            out.replies.push_back("No change.");
            return out;
        case EditResult::Refused:
            if (plan.refusedBy == RefusedBy::Store)
                return Refused(WithProblems("The permission files do not load:", plan.problems));
            if (plan.refusedBy == RefusedBy::Candidate)
                return Refused(WithProblems("That change would leave the permission files broken:", plan.problems));
            return Refused({plan.why});
        case EditResult::OwnerLoses:
            return Refused({"That would take " + plan.why + " away from the host."});
        case EditResult::Changed:
            break;
    }

    // Written before it is published: a failed write leaves the live model as the disk still is.
    const atomic_file::Result wrote = WriteHolderFile(dir, key.kind == HolderKind::Group, key.name,
                                                      plan.deleteFile ? nullptr : &plan.text);
    if (!wrote.ok()) {
        UE_LOGW("permissions: could not write the %s file (step %d, error %lu)",
                key.kind == HolderKind::Group ? "group" : "user", static_cast<int>(wrote.failedAt), wrote.error);
        return Refused({"Could not write the permission file."});
    }
    ReplaceLive(std::move(plan.candidate));
    UE_LOGI("permissions: %s (by %.8s) in %lld us", ue_wrap::log::Text(action.description).c_str(), action.sourceId.c_str(), spentUs());
    // The change stands when the append fails: the log is a record a person reads, and a torn last
    // line is what a crash mid-append costs.
    if (!AppendAction(dir, action, NowSeconds()))
        UE_LOGW("permissions: could not append to actions.jsonl -- the change stands");
    out.outcome = ApplyOutcome::Changed;
    out.replies.push_back("Done: " + action.description);
    return out;
}

std::vector<std::string> Reload(const std::string& actorId) {
    UE_ASSERT_GAME_THREAD("permission_host::Reload");
    if (!coop::moderation::HostedSessionRunning()) return {};
    LiveChecker();
    const auto refuse = [&](std::vector<std::string> lines, const std::string& first) {
        UE_LOGI("permissions: reload by %.8s refused: %s", actorId.c_str(), ue_wrap::log::Text(first).c_str());
        return lines;
    };
    if (g_serverDir.empty()) {
        return refuse({"The server folder is not available."}, "no server folder");
    }
    const std::filesystem::path dir = StoreDir();
    std::vector<HolderText> texts;
    LoadReport report;
    if (auto refusal = ReadForChange(dir, g_seal, &texts, &report); !refusal.empty()) {
        const std::string first = refusal.front();
        return refuse(std::move(refusal), first);
    }
    Model fresh;
    LoadReport loaded = LoadHolders(texts, fresh);
    for (std::string& problem : loaded.problems) report.problems.push_back(std::move(problem));
    if (!ShouldLoad(report))
        return refuse(WithProblems("The permission files do not load:", report.problems), report.problems.front());
    ReplaceLive(std::move(fresh));
    UE_LOGI("permissions: reloaded by %.8s (%d groups, %d users)", actorId.c_str(), loaded.groups, loaded.users);
    return {"Reloaded: " + std::to_string(loaded.groups) + " groups, " + std::to_string(loaded.users) + " users."};
}

const Model& Live() {
    UE_ASSERT_GAME_THREAD("permission_host::Live");
    LiveChecker();
    return g_model;
}

bool StoreBroken() {
    UE_ASSERT_GAME_THREAD("permission_host::StoreBroken");
    LiveChecker();
    return Shut();
}

Sealed StoreSealed() {
    UE_ASSERT_GAME_THREAD("permission_host::StoreSealed");
    LiveChecker();
    if (!g_sealedOut) return Sealed::No;
    return g_seal.oldCopy ? Sealed::OldCopy : Sealed::Unanswered;
}

std::string_view SealedRefusalNow() {
    UE_ASSERT_GAME_THREAD("permission_host::SealedRefusalNow");
    LiveChecker();
    return g_sealedOut ? SealedRefusal(g_seal) : std::string_view();
}

Hosting HostedStore() {
    UE_ASSERT_GAME_THREAD("permission_host::HostedStore");
    if (!coop::moderation::HostedSessionRunning()) return {};
    LiveChecker();  // adopts a pending publish
    return {g_serverDir, g_serverId, g_seal};
}

bool UseSealedRights(const std::wstring& serverDir, const home_seal::Rule& seal) {
    UE_ASSERT_GAME_THREAD("permission_host::UseSealedRights");
    if (!home_seal::Write(serverDir, seal.mine)) {
        UE_LOGW("permissions: the server folder could not be sealed as this PC's -- its rights stay sealed out");
        return false;
    }
    UE_LOGI("permissions: the server folder is sealed as this PC's, as the host answered");
    LiveChecker();  // adopts a pending publish
    if (!coop::moderation::HostedSessionRunning() || g_serverDir != serverDir) return true;
    Model fresh;
    const LoadReport report = LoadStore(StoreDir(), g_seal, fresh);
    if (report.sealedOut) return true;
    for (const std::string& problem : report.problems) UE_LOGW("permissions: %s", ue_wrap::log::Text(problem).c_str());
    if (ShouldLoad(report)) {
        ReplaceLive(std::move(fresh));
        UE_LOGI("permissions: loaded %d group(s), %d user(s)", report.groups, report.users);
    } else if (g_sealedOut) {
        g_broken = true;
        g_sealedOut = false;
        ++g_revision;
    }
    return true;
}

}  // namespace coop::permissions::host
