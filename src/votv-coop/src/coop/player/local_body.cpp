// coop/player/local_body.cpp -- see coop/player/local_body.h.

#include "coop/player/local_body.h"

#include "coop/notice/hint_feed.h"
#include "coop/player/client_model.h"
#include "coop/player/players_registry.h"
#include "coop/player/skin_registry.h"
#include "coop/session/player_handshake.h"
#include "coop/config/config.h"
#include "l10n/l10n.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/hot_path_guard.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/actors/puppet.h"
#include "ue_wrap/core/reflection.h"

#include <atomic>
#include <chrono>
#include <mutex>

namespace coop::local_body {

namespace {

namespace Pup = ue_wrap::puppet;
namespace R = ue_wrap::reflection;
using clock = std::chrono::steady_clock;

std::atomic<coop::net::Session*> g_session{nullptr};

// Game-thread-owned state (boot-thread SetInitialSkin runs before the pump
// ticks -- the SetLocalNickname discipline). The UI reads via the mutex copy.
std::string g_skin;             // the DESIRED local skin
std::string g_backup;           // the shipped skin peers show where g_skin cannot be worn
coop::net::SkinRecord g_record; // what peers are told: RecordOf(g_skin, g_backup)
std::string g_appliedSkin;      // what's applied to the current pawn generation
bool        g_applied = false;
void*       g_pawn = nullptr;   // current pawn generation
int32_t     g_pawnIdx = -1;
void*       g_native = nullptr; // pristine kel mesh of this generation (pre-swap)
int32_t     g_nativeIdx = -1;
clock::time_point g_lastConverge{};
// The choice we have already warned about, so the warning is one per CHOICE and not
// one per tick for as long as a pak stays missing.
std::string g_lastUnwearable;

// Whether a name resolves here, judged once a NAME and kept: `Unknown` never overturns a verdict, and a
// new name is judged afresh.
struct StickyVerdict {
    std::string forName;
    coop::client_model::Wearable verdict = coop::client_model::Wearable::Unknown;

    coop::client_model::Wearable Look(const std::string& name) {
        if (forName != name) {
            forName = name;
            verdict = coop::client_model::Wearable::Unknown;
        }
        if (const auto w = coop::client_model::CanWearSkin(name); w != coop::client_model::Wearable::Unknown)
            verdict = w;
        return verdict;
    }
};
StickyVerdict g_pickVerdict, g_backupVerdict;

std::mutex  g_uiMutex;          // guards g_skinUi and g_backupUi
std::string g_skinUi, g_backupUi;

void SetSkinInternal(const std::string& name) {
    g_skin = name;
    g_record = coop::skins::RecordOf(g_skin, g_backup);
    std::lock_guard<std::mutex> lk(g_uiMutex);
    g_skinUi = name;
    g_backupUi = g_backup;
}

// The one announce: the session is told when what it is told of this player moved from `before`.
void AnnounceIfChanged(const coop::net::SkinRecord& before) {
    if (g_record == before) return;
    if (coop::net::Session* s = g_session.load(std::memory_order_acquire))
        coop::player_handshake::AnnounceLocalSkin(*s, g_record);
}

}  // namespace

void SetInitialSkin(const std::string& pick, const std::string& backup) {
    // A MALFORMED ini value falls back to the STOCK BODY. The retired `kDefaultSkinName`
    // named a PAK skin, so on an install not carrying it the "default" was one more name
    // that cannot load. `dr_kel` ships with the game and always resolves.
    g_backup = backup;
    SetSkinInternal(coop::skins::IsValidSkinName(pick) ? pick
                                                       : std::string(coop::skins::kNativeSkinName));
}

const coop::net::SkinRecord& LocalSkinRecord() { return g_record; }

const std::string& LocalSkinName() { return g_skin; }

std::string LocalSkinNameCopy() {
    std::lock_guard<std::mutex> lk(g_uiMutex);
    return g_skinUi;
}

std::string LocalBackupSkinCopy() {
    std::lock_guard<std::mutex> lk(g_uiMutex);
    return g_backupUi;
}

void* NativeBodyMesh() {
    if (g_native && R::IsLiveByIndex(g_native, g_nativeIdx)) return g_native;
    return nullptr;
}

void RequestSkin(const std::string& name) {
    if (!coop::skins::IsValidSkinName(name)) {
        UE_LOGW("local_body: RequestSkin('%s') rejected (invalid name)", name.c_str());
        return;
    }
    ue_wrap::game_thread::Post([name] {
        // RESOLVE BEFORE COMMITTING, and the order is the point. A name we cannot load here
        // is usually one no peer can load either: the skin list offers the stem of every
        // .pak under LogicMods, so another mod's pak is offered as a skin and is a skin
        // nowhere. Persisting and announcing first would send that name out, every peer
        // would fail the same load and show the backup, while this machine
        // kept the skin it was already wearing -- because the apply failed, nothing
        // overwrote it -- so the player would see themselves in one skin and everyone else
        // would see them in another, permanently. A value we have just proven we cannot
        // honour must not be persisted, must not be announced, and must not replace the one
        // that works.
        // THE SAME PREDICATE THE APPLY ENFORCES: asking for the mesh alone is weaker, since a
        // pak with a mesh but no atlas passes here and then fails to apply on the next tick.
        // Refused only on a DEFINITE No: `Unknown` means the resolver declined to ask inside
        // its retry window, and refusing a legitimate pick on a throttle would be a worse
        // failure than letting the apply heal it.
        if (coop::client_model::CanWearSkin(name) == coop::client_model::Wearable::No) {
            UE_LOGW("local_body: skin '%s' cannot be worn on this machine -- keeping '%s'; "
                    "not persisted and not announced", name.c_str(), g_skin.c_str());
            char line[256];
            if (l10n::Fmt(line, sizeof(line),
                          l10n::T("Skin '%s' is not installed here -- keeping your current one"),
                          name.c_str()) >= 0)
                coop::hint_feed::Say(std::string(line), coop::hint_feed::Kind::Refusal);
            return;
        }
        // Persist only what resolved. (File IO from the game thread is what the ordering
        // costs; it is one ini write per deliberate skin change, not a hot path.)
        coop::config::WriteIniValue(coop::config_registry::rows::player_skin, name.c_str());
        const coop::net::SkinRecord before = g_record;
        // A shipped pick is what peers without a later pak pick are to see.
        if (coop::skins::ShippedNumber(name) != 0) {
            coop::config::SetValue(coop::config_registry::rows::player_backup_skin, name.c_str());
            g_backup = name;
        }
        SetSkinInternal(name);
        g_applied = false;  // Tick re-applies to the local pawn (also un-latches a pak-missing skip)
        UE_LOGI("local_body: skin -> '%s' (persisted; applying to local body + announcing)", name.c_str());
        AnnounceIfChanged(before);
    });
}

bool RequestBackupSkin(const std::string& name) {
    if (coop::skins::ShippedNumber(name) == 0) {
        UE_LOGW("local_body: RequestBackupSkin('%s') rejected (not a shipped skin)", name.c_str());
        return false;
    }
    {
        std::lock_guard<std::mutex> lk(g_uiMutex);
        g_backupUi = name;   // the row reads it at once; the rest follows on the game thread
    }
    ue_wrap::game_thread::Post([name] {
        const coop::net::SkinRecord before = g_record;
        coop::config::SetValue(coop::config_registry::rows::player_backup_skin, name.c_str());
        g_backup = name;
        SetSkinInternal(g_skin);   // the record is made of both
        UE_LOGI("local_body: backup skin -> '%s' (persisted)", name.c_str());
        AnnounceIfChanged(before);
    });
    return true;
}

void Install(coop::net::Session* session) {
    g_session.store(session, std::memory_order_release);
}

void Tick() {
    UE_ASSERT_GAME_THREAD("local_body::Tick");
    void* local = coop::players::Registry::Get().Local();
    if (!local) {
        g_pawn = nullptr;  // level transition/menu: next pawn is a fresh generation
        return;
    }
    if (local != g_pawn || !R::IsLiveByIndex(g_pawn, g_pawnIdx)) {
        // New pawn generation (first world, level change, respawn): re-capture the
        // pristine kel mesh BEFORE any swap and re-apply the desired skin.
        g_pawn = local;
        g_pawnIdx = R::InternalIndexOf(local);
        g_native = nullptr;
        g_nativeIdx = -1;
        g_applied = false;
    }
    if (!g_native) {
        void* mesh = Pup::GetMeshPlayerVisibleAsset(local);
        if (!mesh) return;  // save-load hasn't dressed the player yet -- wait
        g_native = mesh;
        g_nativeIdx = R::InternalIndexOf(mesh);
        UE_LOGI("local_body: native kel mesh captured (%p) for pawn %p", g_native, g_pawn);
    }

    // THE CHOICE AND THE WORN BODY ARE TWO VALUES. `g_skin` is what the player CHOSE: it is
    // persisted, announced and restored from the ini, and nothing local may overwrite it.
    // What this body can actually put on is DERIVED every tick from whether the choice
    // resolves here. Writing a fallback back into `g_skin` would turn a local, momentary
    // observation into a global, permanent verdict: a texture that had not finished loading
    // in the join window, a deferral the resolver expects a retry to heal, would destroy the
    // player's saved skin and take it off every peer that COULD render it.
    //
    // Only a DEFINITE `No` degrades the body. `Unknown` means the resolver declined to ask
    // inside its retry window, so we keep trying the real choice and let the apply heal.
    // THE VERDICT IS STICKY PER CHOICE, and `Unknown` never overturns one. The resolver
    // refuses to re-probe inside a 5 s window, so a plain per-tick read alternates
    // No -> Unknown -> No forever, and the worn body flip-flops between the fallback and a
    // doomed re-apply every five seconds, warning the player each time. A decision this
    // expensive to reach is kept until the CHOICE changes or the asset turns up.
    static const std::string stock(coop::skins::kNativeSkinName);
    const bool cannotWear = g_pickVerdict.Look(g_skin) == coop::client_model::Wearable::No;
    // Where the choice cannot be worn here, the body wears the backup, and dr_kel where that cannot either.
    const std::string* body = &g_skin;
    if (cannotWear)
        body = g_backupVerdict.Look(g_backup) == coop::client_model::Wearable::No ? &stock : &g_backup;
    const std::string& worn = *body;
    if (cannotWear && g_lastUnwearable != g_skin) {
        // ONCE PER CHOICE, not per tick: this is reached every tick while a chosen pak is
        // missing, and the peers are told nothing because the CHOICE still stands -- one that
        // owns the pak renders it correctly, and one without it shows the backup.
        g_lastUnwearable = g_skin;
        UE_LOGW("local_body: skin '%s' cannot be worn here -- wearing '%s'; the "
                "CHOICE is kept (install the pak that carries it under "
                "Content/Paks/LogicMods -- any subfolder; the four scientists live in "
                "scientists.pak)", g_skin.c_str(), worn.c_str());
        // NO CHAT LINE HERE, and the distinction is who ACTED. `RequestSkin` says something
        // because the player just clicked a skin and deserves to know their click was
        // refused. This path is reached with the player doing NOTHING -- an ini value whose
        // pak is not installed -- and there is nothing for them to do about it at that
        // moment. Narrating it puts a sentence about another mod's pak in front of someone
        // who never chose it as a skin.
        // The log line above is for us; the picker refusing the pick is for them.
    }
    if (!cannotWear) g_lastUnwearable.clear();

    if (!g_applied || g_appliedSkin != worn) {
        // LATCHED EITHER WAY. A failure here is transient by construction (the mesh resolved
        // and its atlas has not, or a component was momentarily unwritable), and the 1 Hz
        // converge below is what retries it. Leaving it unlatched re-entered this block at
        // pump rate -- ~500 ProcessEvent dispatches a second, plus a flushed error line per
        // component per tick when the cause was an unresolved mesh setter.
        coop::client_model::ApplySkinToBody(local, worn, g_native);
        g_applied = true;
        g_appliedSkin = worn;
        g_lastConverge = clock::now();
        return;
    }

    // 1 Hz convergence: detect a game-side re-dress (save-load, sleep, ragdoll
    // recovery...) that silently reverted the visible mesh. Re-apply + LOG the
    // event so the exact seam can be hooked once we know it exists.
    const auto now = clock::now();
    if (now - g_lastConverge < std::chrono::seconds(1)) return;
    g_lastConverge = now;
    void* expected = coop::client_model::IsNativeSkin(g_appliedSkin)
                         ? g_native
                         : coop::client_model::GetSkinMesh(g_appliedSkin);
    if (!expected) return;
    void* comp = Pup::GetMeshPlayerVisibleComponent(local);
    void* cur = comp ? Pup::GetComponentSkeletalMeshAsset(comp) : nullptr;
    if (cur && cur != expected) {
        UE_LOGW("local_body: game re-dressed the local body (mesh %p != expected %p) -- "
                "re-applying skin '%s' (tell the devs WHAT you did just before this line)",
                cur, expected, g_appliedSkin.c_str());
        g_applied = false;
    }
}

}  // namespace coop::local_body
