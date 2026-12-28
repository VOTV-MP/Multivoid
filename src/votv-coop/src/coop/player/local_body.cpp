// coop/player/local_body.cpp -- see coop/player/local_body.h.

#include "coop/player/local_body.h"

#include "coop/net/session.h"
#include "coop/notice/hint_feed.h"
#include "coop/player/client_model.h"
#include "coop/player/file_skin_source.h"
#include "coop/player/plate_lift.h"
#include "coop/player/players_registry.h"
#include "coop/player/skin_effects.h"  // TakeWaited
#include "coop/player/skin_label.h"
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
#include <set>

namespace coop::local_body {

coop::subscription::SubscriberList<> skinMoved{"local_body::skinMoved"};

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
bool        g_rigWaits = false;   // the last apply put the mesh on and its rig waits for its class's load
void*       g_pawn = nullptr;   // current pawn generation
R::SlotId     g_pawnIdx;
void*       g_native = nullptr; // pristine kel mesh of this generation (pre-swap)
R::SlotId     g_nativeIdx;
clock::time_point g_lastConverge{};
// The choice we have already warned about, so the warning is one per CHOICE and not
// one per tick for as long as a pak stays missing.
std::string g_lastUnwearable;
std::string g_pickedHere;       // the skin file picked in this process: a failure of it is told
bool        g_filesRead = false;   // the skin folder was asked for, for a pick of an earlier run
bool        g_toldOnlyYou = false; // told this session that others see the backup of a skin file
bool        g_onStandIn = false;   // this body wears another than the pick, as last told to skinMoved
std::set<std::string> g_saidGone;  // the skin files said to be gone, each once a process

std::mutex  g_uiMutex;          // guards g_skinUi and g_backupUi
std::string g_skinUi, g_backupUi;

PickListener g_pickListener;    // set once at boot, before any pick

void SetSkinInternal(const std::string& name) {
    g_skin = name;
    g_record = coop::skins::RecordOf(g_skin, g_backup, coop::file_skins::SharedId(g_skin));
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

uint32_t g_saidOnlyYou = 0;  // how often TellOnlyYou has spoken in this process, which a drill reads

// Whether others see the backup of this player's file for no reason the server tells by itself.
bool OnlyYouSeeIt() { return g_record.tag == coop::net::kSkinTagOwn && coop::file_skins::OnlyMine(g_skin); }

// A skin file the server gives nobody is this player's alone: said once a session, when somebody else is there to see
// the backup.
void TellOnlyYou() {
    if (g_toldOnlyYou) return;
    g_toldOnlyYou = true;
    ++g_saidOnlyYou;
    coop::hint_feed::Say(l10n::T("Only you see this skin. The others see your backup skin."),
                         coop::hint_feed::Kind::Notice);
}

}  // namespace

uint32_t SaidOnlyYou() { return g_saidOnlyYou; }

void SayPickGone() {
    UE_ASSERT_GAME_THREAD("local_body::SayPickGone");
    if (!coop::skins::IsFileSkin(g_skin) || !g_saidGone.insert(g_skin).second) return;
    UE_LOGW("local_body: the skin folder holds no good file of the pick -- the backup is worn; the choice is kept");
    coop::hint_feed::Say(l10n::T("The skin file you chose is gone or damaged: you wear your backup skin."),
                         coop::hint_feed::Kind::Refusal);
}

uint32_t SaidPickGone() { return static_cast<uint32_t>(g_saidGone.size()); }

void SetInitialSkin(const std::string& pick, const std::string& backup) {
    // A MALFORMED ini value falls back to the STOCK BODY. The retired `kDefaultSkinName`
    // named a PAK skin, so on an install not carrying it the "default" was one more name
    // that cannot load. `dr_kel` ships with the game and always resolves.
    g_backup = backup;
    const bool pickable = coop::skins::IsValidSkinName(pick) && !coop::skins::IsHostSkin(pick);
    SetSkinInternal(pickable ? pick : std::string(coop::skins::kNativeSkinName));
}

const coop::net::SkinRecord& LocalSkinRecord() { return g_record; }

const std::string& LocalSkinName() { return g_skin; }

// THE CHOICE AND THE WORN BODY ARE TWO VALUES. `g_skin` is what the player CHOSE: it is persisted, announced and
// restored from the ini, and nothing local may overwrite it. What this body can put on is DERIVED from whether the
// choice resolves here: writing a fallback back into `g_skin` would turn a momentary observation (a texture not yet
// loaded in the join window) into a permanent verdict and take the skin off every peer that could render it.
// A skin the installed list does not hold keeps the body on the backup; one that did not load is asked again after a few
// seconds.
const std::string& BodySkin() {
    static const std::string stock(coop::skins::kNativeSkinName);
    if (coop::client_model::CanWearSkin(g_skin)) return g_skin;
    return coop::client_model::CanWearSkin(g_backup) ? g_backup : stock;
}

std::string LocalSkinNameCopy() {
    std::lock_guard<std::mutex> lk(g_uiMutex);
    return g_skinUi;
}

std::string LocalBackupSkinCopy() {
    std::lock_guard<std::mutex> lk(g_uiMutex);
    return g_backupUi;
}

void* NativeBodyMesh() {
    if (g_native && R::IsLiveAt(g_native, g_nativeIdx)) return g_native;
    return nullptr;
}

namespace {
// A pick is worn at once and its line in the file is written then, after the page's Apply has answered, so a line that
// could not be written is said here and not at the page's foot.
void SayNotKept() {
    coop::hint_feed::Say(l10n::T("Your body skin could not be saved. It will be gone after you close the game."),
                         coop::hint_feed::Kind::Refusal);
}
}  // namespace

void RequestSkin(const std::string& name) {
    if (!coop::skins::IsValidSkinName(name) || coop::skins::IsHostSkin(name)) {  // another player's skin is no pick
        UE_LOGW("local_body: RequestSkin('%s') rejected (invalid name)", name.c_str());
        return;
    }
    ue_wrap::game_thread::Post([name] {
        // RESOLVE BEFORE COMMITTING, and the order is the point. A name we cannot load here
        // (a listed skin whose assets do not load, say one made for another game version, or a
        // name no pak holds) is usually one no peer can load either. Persisting and announcing
        // first would send that name out, every peer would fail the same load and show the backup, while this machine
        // kept the skin it was already wearing -- because the apply failed, nothing
        // overwrote it -- so the player would see themselves in one skin and everyone else
        // would see them in another, permanently. A value we have just proven we cannot
        // honour must not be persisted, must not be announced, and must not replace the one
        // that works.
        // THE SAME PREDICATE THE APPLY ENFORCES: asking for the mesh alone is weaker, since a
        // pak with a mesh but no atlas passes here and then fails to apply on the next tick.
        // A click deserves a real question: a miss kept from an earlier one is asked of the disk again.
        coop::client_model::ForgetMisses();
        // A skin file is taken once its file is checked, and built after: the body wears the backup meanwhile.
        const bool file = coop::skins::IsFileSkin(name);
        if (file ? !coop::file_skins::Held(name) : !coop::client_model::CanWearSkin(name)) {
            UE_LOGW("local_body: skin '%s' cannot be worn on this machine -- keeping '%s'; "
                    "not persisted and not announced", name.c_str(), g_skin.c_str());
            char line[256];
            if (l10n::Fmt(line, sizeof(line),
                          l10n::T("Skin '%s' is not installed here -- keeping your current one"),
                          coop::skin_label::Of(name).c_str()) >= 0)
                coop::hint_feed::Say(std::string(line), coop::hint_feed::Kind::Refusal);
            return;
        }
        // Persist only what resolved. (File IO from the game thread is what the ordering
        // costs; it is one ini write per deliberate skin change, not a hot path.)
        bool kept = coop::config::WriteIniValue(coop::config_registry::rows::player_skin, name.c_str());
        const coop::net::SkinRecord before = g_record;
        // A shipped pick is what peers without a later pak pick are to see.
        if (coop::skins::ShippedNumber(name) != 0) {
            kept = coop::config::SetValue(coop::config_registry::rows::player_backup_skin, name.c_str()) ==
                       coop::config::SetResult::Saved && kept;
            g_backup = name;
        }
        if (!kept) SayNotKept();
        if (g_pickListener.picked) g_pickListener.picked(name);  // what the server gives out, before the record
        const bool moved = g_skin != name;
        SetSkinInternal(name);
        g_applied = false;  // Tick re-applies to the local pawn (also un-latches a pak-missing skip)
        UE_LOGI("local_body: skin -> '%s' (%s; applying to local body + announcing)", name.c_str(),
                kept ? "persisted" : "NOT persisted");
        AnnounceIfChanged(before);
        if (g_pickListener.announced) g_pickListener.announced();
        if (moved) skinMoved.Call();
        g_lastUnwearable.clear();  // a new pick's failure is said anew
        if (file) {
            g_pickedHere = name;
            coop::net::Session* const s = g_session.load(std::memory_order_acquire);
            if (s && s->connected() && OnlyYouSeeIt()) TellOnlyYou();
        }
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
        const bool kept = coop::config::SetValue(coop::config_registry::rows::player_backup_skin, name.c_str()) ==
                          coop::config::SetResult::Saved;
        if (!kept) SayNotKept();
        g_backup = name;
        SetSkinInternal(g_skin);   // the record is made of both
        UE_LOGI("local_body: backup skin -> '%s' (%s)", name.c_str(), kept ? "persisted" : "NOT persisted");
        AnnounceIfChanged(before);
    });
    return true;
}

void SetPickListener(const PickListener& listener) { g_pickListener = listener; }

void RemakeRecord() {
    UE_ASSERT_GAME_THREAD("local_body::RemakeRecord");
    const coop::net::SkinRecord before = g_record;
    SetSkinInternal(g_skin);
    coop::net::Session* const s = g_session.load(std::memory_order_acquire);
    if (s && s->connected()) AnnounceIfChanged(before);  // with nobody there, a join carries it
}

void Install(coop::net::Session* session) {
    g_session.store(session, std::memory_order_release);
}

void OnSessionEnd() {
    UE_ASSERT_GAME_THREAD("local_body::OnSessionEnd");
    g_toldOnlyYou = false;
}

void Tick() {
    UE_ASSERT_GAME_THREAD("local_body::Tick");
    // A skin file picked in an earlier run: the folder is read once, so that the skin can be made.
    if (!g_filesRead && coop::skins::IsFileSkin(g_skin)) {
        g_filesRead = true;
        coop::file_skins::Refresh();
    }
    void* local = coop::players::Registry::Get().Local();
    if (!local) {
        g_pawn = nullptr;  // level transition/menu: next pawn is a fresh generation
        return;
    }
    if (local != g_pawn || !R::IsLiveAt(g_pawn, g_pawnIdx)) {
        // New pawn generation (first world, level change, respawn): re-capture the
        // pristine kel mesh BEFORE any swap and re-apply the desired skin.
        g_pawn = local;
        g_pawnIdx = R::SlotOf(local);
        g_native = nullptr;
        g_nativeIdx = {};
        g_applied = false;
        // A miss kept from the load of this world says nothing of the world that stands now.
        coop::client_model::ForgetMisses();
    }
    if (!g_native) {
        void* mesh = Pup::GetMeshPlayerVisibleAsset(local);
        if (!mesh) return;  // save-load hasn't dressed the player yet -- wait
        g_native = mesh;
        g_nativeIdx = R::SlotOf(mesh);
        UE_LOGI("local_body: native kel mesh captured (%p) for pawn %p", g_native, g_pawn);
        // The one moment a body surely wears it: a nameplate's lift over another skin's head is counted from this one's.
        coop::plate_lift::NoteNativeBody(Pup::GetMeshPlayerVisibleComponent(local));
    }

    // Asked each tick (BodySkin): the body moves to the pick once a probe finds it.
    const std::string& worn = BodySkin();
    const bool cannotWear = worn != g_skin;
    if (cannotWear != g_onStandIn) {
        g_onStandIn = cannotWear;
        skinMoved.Call();
    }
    if (cannotWear && coop::skins::IsFileSkin(g_skin)) {
        // Nothing while it is being made; once per choice when it cannot be.
        if (g_lastUnwearable != g_skin && coop::client_model::CanWear(g_skin) == coop::client_model::Wearable::No) {
            g_lastUnwearable = g_skin;
            UE_LOGW("local_body: the skin file %s cannot be worn -- wearing '%s'; the choice is kept",
                    g_skin.c_str(), worn.c_str());
            char line[256];
            // A file the folder no longer holds is said by SayPickGone instead.
            if (g_pickedHere == g_skin && coop::file_skins::Held(g_skin) &&
                l10n::Fmt(line, sizeof(line), l10n::T("Your skin '%s' could not be loaded. You wear your backup skin."),
                          coop::skin_label::Of(g_skin).c_str()) >= 0)
                coop::hint_feed::Say(std::string(line), coop::hint_feed::Kind::Refusal);
        }
    } else if (cannotWear && g_lastUnwearable != g_skin) {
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
    if (!g_toldOnlyYou && !cannotWear && coop::skins::IsFileSkin(g_skin) && OnlyYouSeeIt()) {
        coop::net::Session* const s = g_session.load(std::memory_order_acquire);
        if (s && s->AnyWorldReadyPeer()) TellOnlyYou();
    }

    if (!g_applied || g_appliedSkin != worn) {
        // LATCHED EITHER WAY. A failure here is transient by construction (the mesh resolved
        // and its atlas has not, or a component was momentarily unwritable), and the 1 Hz
        // converge below is what retries it. Leaving it unlatched re-entered this block at
        // pump rate -- ~500 ProcessEvent dispatches a second, plus a flushed error line per
        // component per tick when the cause was an unresolved mesh setter.
        coop::client_model::ApplySkinToBody(local, worn, g_native);
        g_rigWaits = coop::skin_effects::TakeWaited();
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
    if (g_rigWaits) {  // the mesh is right and its rig is not built: apply again
        g_applied = false;
        return;
    }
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
