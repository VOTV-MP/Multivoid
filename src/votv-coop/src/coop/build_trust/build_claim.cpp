// coop/build_trust/build_claim.cpp -- what this process says about its build: the claim its Join, its
// lobby announce, its menu label and its own verdict on a joiner speak of. It is Self(), or what the dev
// row build_claim_file puts in its place, made once when the settings are readable and published through
// an atomic pointer as Self() is.

#include "coop/build_trust/build_trust.h"

#include "self_identity_detail.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/protocol.h"  // kProtocolVersion -- the build number a claimed signature must name
#include "coop/text/utf8_codec.h"
#include "coop/version.h"
#include "l10n/l10n.h"
#include "ue_wrap/core/log.h"

#include <atomic>
#include <chrono>
#include <cstring>
#include <string>

namespace coop::build_trust {
namespace {

struct Published {
    BuildIdentity id;
    bool isSigned = false;
};
Published g_claim;
std::atomic<const Published*> g_published{nullptr};

const Published* ReadPublished() {
    const Published* p = g_published.load(std::memory_order_acquire);
    if (p != nullptr) return p;
    static std::atomic<bool> said{false};
    if (!said.exchange(true, std::memory_order_relaxed)) UE_LOGE("build claim: read before it was published");
    return nullptr;
}

// What build_claim_file says, over `claim`: "none" keeps the hash and drops the signature; a path names a
// file in main.dll.sig's grammar whose key, hash and signature become the claim's, for this build's own
// game target and number, as a host reads them. A file that may not stand leaves the claim as it was.
void ApplyClaimRow(BuildIdentity* claim) {
    const std::string row = coop::config::ResolveString(coop::config_registry::rows::build_claim_file);
    if (row.empty()) return;
    if (row == "none") {
        if (claim->step == SelfStep::SigPresent) {
            claim->step = SelfStep::NoSigFile;
            claim->sig = SigFile{};
        }
        UE_LOGI("build claim: build_claim_file=none, this build's hash without its signature");
        return;
    }
    std::string text;
    SigFile file;
    const char* why = nullptr;
    if (ReadSigText(coop::text::FromUtf8Lossy(row.data(), row.size()), &text) != SelfStep::SigPresent)
        why = "cannot be read";
    else if (!ParseSigFile(text, &file))
        why = "is not a signature file";
    else
        why = ClaimFileRefusal(file);
    if (why != nullptr) {
        UE_LOGE("build claim: the file build_claim_file names %s -- this build speaks for itself", why);
        return;
    }
    std::memcpy(claim->sha256, file.sha256, kShaBytes);
    file.target = coop::version::kGameTarget;
    file.build = static_cast<uint32_t>(coop::net::kProtocolVersion);
    claim->sig = std::move(file);
    claim->step = SelfStep::SigPresent;
    UE_LOGI("build claim: taken from the file build_claim_file names");
}

}  // namespace

const char* ClaimFileRefusal(const SigFile& file) {
    if (file.keyId != kTestKeyId) return "is not signed by the test key";
    if (std::memcmp(file.sha256, "TEST", 4) != 0) return "names a hash that does not begin with TEST";
    return nullptr;
}

void PublishClaim() {
    if (g_published.load(std::memory_order_acquire) != nullptr) return;
    g_claim.id = Self();
    ApplyClaimRow(&g_claim.id);
    const auto t0 = std::chrono::steady_clock::now();
    g_claim.isSigned = g_claim.id.step == SelfStep::SigPresent && SignatureVerifies(g_claim.id.sig, TrustsTestKey());
    const long long us = std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - t0).count();
    g_published.store(&g_claim, std::memory_order_release);
    UE_LOGI("build claim: %s (%s), checked in %lld us", g_claim.isSigned ? "signature verified" : "no verified signature",
            StepName(g_claim.id.step), us);
}

bool ClaimPublished() { return g_published.load(std::memory_order_acquire) != nullptr; }

const BuildIdentity& Claim() {
    static const BuildIdentity kNotComputed{};
    const Published* p = ReadPublished();
    return p != nullptr ? p->id : kNotComputed;
}

bool ClaimIsSigned() {
    const Published* p = ReadPublished();
    return p != nullptr && p->isSigned;
}

bool TrustsTestKey() { return coop::config::ResolveFlag(coop::config_registry::rows::build_trust_test_key); }

const char* StatusSuffix() { return ClaimIsSigned() ? "" : l10n::T("(unofficial build)"); }

BuildClaim ReadBuildClaim() {
    BuildClaim c;
    const BuildIdentity& id = Claim();
    if (id.step < SelfStep::NoSigFile) return c;
    c.present = true;
    c.sha = HexLower(id.sha256, kShaBytes);
    if (id.step == SelfStep::SigPresent) {
        c.key = id.sig.keyId;
        c.sig = HexLower(id.sig.sig, kSigBytes);
    }
    return c;
}

}  // namespace coop::build_trust
