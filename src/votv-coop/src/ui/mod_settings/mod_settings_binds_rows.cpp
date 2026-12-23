// ui/mod_settings/mod_settings_binds_rows.cpp -- the mod's keys (voice, ping, chat, the server list, the cheat menu, the
// free camera, the screenshot) as rows
// of the game's own Binds screen: one area of ours in the screen's list, headed like the game's own categories, over the
// game's own key rows (uicomp_keybindSlot_C). Our rows never enter the game's save arrays (an index past them would grow the arrays and add a bogus
// input mapping); each is a widget the screen owns and the key row's config value is what it shows. See
// mod_settings_binds_detail.h.

#include "mod_settings_binds_detail.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/input/key_token.h"
#include "coop/text/utf8_codec.h"
#include "l10n/l10n.h"
#include "l10n/mark.h"
#include "ui/event_binds.h"
#include "ui/mod_settings/mod_settings.h"
#include "ui/mod_settings/mod_settings_calls.h"
#include "ui/native_screen.h"
#include "ui/mod_keys.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/field_io.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine_widget.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_state.h"

#include <string>

namespace ui::mod_settings::detail::binds {
namespace {

namespace R   = ue_wrap::reflection;
namespace U   = ue_wrap::umg;
namespace NS  = ui::native_screen;
namespace FIO = ue_wrap::field_io;
namespace E   = ue_wrap::engine;
namespace CR  = coop::config_registry;
namespace CF  = coop::config;
namespace OH  = ui::mod_keys;

constexpr const char* kHeader = L10N_MARK("Multiplayer: Keys");

// A key the player pressed that a row cannot hold: the row says so beside its name until the next key is given. The owned
// note also stands on the ping's and the cheats' rows while another function or an event holds their key.
constexpr const char* kNoteOwned    = L10N_MARK("That key is one Multivoid already uses.");
constexpr const char* kNoteEscape   = L10N_MARK("Escape cannot be used here.");
constexpr const char* kNoteUnusable = L10N_MARK("That key cannot be used here.");
constexpr const char* kNoteNeedsKey = L10N_MARK("This needs a key.");

constexpr uint8_t kCollapsed = 1, kSelfHitTestInvisible = 4;   // ESlateVisibility, as the game's own setBind sets them

bool g_noOwnedRefusal = false;   // dev red arm: a key the mod uses is taken by a row all the same
bool g_cheatRowsStay = false;    // dev red arm: the cheats' lines stand with cheats off

// What each row is: its config row, the label's msgid, the mod function the key it holds is, whether an empty key is allowed
// (whisper, radio, mute, ping, the free camera and the screenshot are off without one; push to talk, chat, the server list
// and the cheat menu fall back to their default key, since an empty token would show None while the default still acts),
// the label's context, and for a line that stands only under a condition, the condition.
struct Def {
    const CR::StringRow* row;
    const char*          label;
    OH::Function         owner;
    bool                 mayBeEmpty;
    const char*          context = nullptr;   // the label's message context, when the word alone means something else
    bool (*shown)() = nullptr;                // whether the line stands now; null: always
};

const Def* Defs() {
    static const Def kDefs[kRowCount] = {
        {&CR::rows::voice_ptt_key,       L10N_MARK("Push to talk"),       OH::Function::PushToTalk, false},
        {&CR::rows::voice_radio_ptt_key, L10N_MARK("Radio push to talk"), OH::Function::Radio,      true},
        {&CR::rows::voice_whisper_key,   L10N_MARK("Whisper"),            OH::Function::Whisper,    true},
        {&CR::rows::voice_mute_key,      L10N_MARK("Mute microphone"),    OH::Function::MicMute,    true},
        {&CR::rows::ping_key,            L10N_MARK_C("key", "Ping"),      OH::Function::Ping,       true, "key"},
        {&CR::rows::chat_key,            L10N_MARK_C("key", "Chat"),      OH::Function::Chat,       false, "key"},
        {&CR::rows::ui_menu_key,         L10N_MARK("Server list (main menu)"), OH::Function::Menu, false},
        {&CR::rows::cheats_menu_key,     L10N_MARK("Cheat menu"),         OH::Function::CheatMenu,  false, nullptr,
         &OH::CheatKeysShown},
        {&CR::rows::cheats_camera_key,   L10N_MARK("Free camera"),        OH::Function::Freecam,    true, nullptr,
         &OH::CheatKeysShown},
        {&CR::rows::ui_screenshot_key,   L10N_MARK("Screenshot"),         OH::Function::Screenshot, true},
    };
    return kDefs;
}

// Chat, the two menus and the free camera swallow the press they take, so a mouse button, which would swallow a click, is
// no key of theirs. A code of the key table: the mouse buttons come first in it.
bool NotForMouse(OH::Function owner, int vk) {
    const bool takes = owner == OH::Function::Chat || owner == OH::Function::Menu || owner == OH::Function::CheatMenu ||
                       owner == OH::Function::Freecam;
    return takes && vk <= 0x06;
}

// Who holds `vk` against a row of `owner`, in words for the log, or null: another function of the mod's, or an event bound to
// it. The ping's row alone gives way to an event, and says so beside its name.
const char* HolderOf(uint16_t vk, OH::Function owner) {
    const OH::Function other = OH::FunctionOnKey(vk, 0, owner);
    if (other != OH::Function::None && other != owner) return OH::Name(other);
    return owner != OH::Function::Ping && ui::event_binds::SavedBindOnKey(vk) ? "event" : nullptr;
}

const char* LabelOf(size_t i) {
    const Def& d = Defs()[i];
    return d.context ? l10n::Tc(d.context, d.label) : l10n::T(d.label);
}

// The objects of the area, held across ticks by slot and serial.
struct State {
    ue_wrap::CachedObjRef screen;           // the ui_keybinds_C the area was added to
    ue_wrap::CachedObjRef scroll;           // its ScrollBox_slots
    ue_wrap::CachedObjRef area;
    ue_wrap::CachedObjRef body;
    ue_wrap::CachedObjRef row[kRowCount];   // the uicomp_keybindSlot_C of each row
    uint8_t ownVis[kRowCount] = {};          // each row widget's own visibility as made, given back when its line stands
};
State& St() {
    static State s;
    return s;
}

std::wstring Wide(const char* utf8) { return coop::text::FromUtf8Lossy(utf8); }

std::string DefaultTokenOf(size_t i) {
    const char* d = Defs()[i].row->row->defS;
    return d ? d : "";
}
// The key the row's config holds in effect: on a row that may not be empty a token that names no key is the default key, as
// the key's own reader takes it (voice_chat, mod_keys).
std::string TokenOf(size_t i) {
    std::string t = CF::ResolveString(*Defs()[i].row);
    if (!Defs()[i].mayBeEmpty && coop::input::key_token::KeyOfToken(t) == 0) t = DefaultTokenOf(i);
    return t;
}

// A token as the FKey its widget holds: "None" when the token is empty, and for a token no key of the table has (said).
R::FName FKeyOfToken(const std::string& token, const char* rowKey) {
    const char* name = KeyNameOfToken(token);
    if (!name) {
        UE_LOGW("%s: binds: %s holds '%s', which names no key the Binds screen can show; it shows None", kTag, rowKey,
                token.c_str());
        name = "None";
    }
    return ue_wrap::fname_utils::StringToFName(Wide(name));
}

// The row's name, and under it the reason the last key was refused.
void ShowName(size_t i, const char* note) {
    void* const slot = St().row[i].Get();
    void* const text = slot ? NS::DonorField(slot, L"text_name") : nullptr;
    if (!text) return;
    std::wstring s = Wide(LabelOf(i));
    if (note) s += L" -- " + Wide(l10n::T(note));
    calls::SetText(text, L"TextBlock", L"SetText", L"InText", s.c_str());  // deslop: allow raw-string -- the label's and the note's translations from the catalogue
}

// What stands beside a row's name with no key just refused. The ping's and the cheats' keys give way to any other function
// of ours and to an event bound to them, and their rows say so.
const char* StandingNote(size_t i) {
    const OH::Function owner = Defs()[i].owner;
    if (owner != OH::Function::Ping && owner != OH::Function::CheatMenu && owner != OH::Function::Freecam) return nullptr;
    const int vk = coop::input::key_token::KeyOfToken(TokenOf(i));
    if (vk == 0) return nullptr;
    const auto code = static_cast<uint16_t>(vk);
    // None is free too: right after the row is written, the ping's own key still reads the old one for a frame.
    const OH::Function other = OH::FunctionOnKey(code, 0, owner);
    const bool held = (other != OH::Function::None && other != owner) || ui::event_binds::EventBindOnKey(code);
    return held ? kNoteOwned : nullptr;
}

// A line that stands only under a condition is shown, or collapsed, as the condition says now.
void ShowShownRows() {
    for (size_t i = 0; i < kRowCount; ++i) {
        const Def& d = Defs()[i];
        void* const w = St().row[i].Get();
        if (w && d.shown) E::SetWidgetVisibility(w, d.shown() || g_cheatRowsStay ? St().ownVis[i] : kCollapsed);
    }
}

void ShowStandingNotes() {
    for (size_t i = 0; i < kRowCount; ++i) ShowName(i, StandingNote(i));
}

// The row shows the key its config row holds: its widget's key is written and the row's own upd() puts the name on its button and
// colours it by the default.
void ShowKey(size_t i) {
    void* const slot = St().row[i].Get();
    if (!slot) return;
    if (!FIO::WriteKeyProperty(slot, L"data", L"key_", FKeyOfToken(TokenOf(i), Defs()[i].row->row->key))) return;
    calls::Void(slot, nullptr, L"upd");
}

// Whether the area is in the scroll box and every row in the area.
bool IsListedIn(void* scroll) {
    State& s = St();
    void* const area = s.area.Get();
    void* const body = s.body.Get();
    if (!area || !body || U::IndexOfChild(scroll, area) < 0) return false;
    for (const ue_wrap::CachedObjRef& r : s.row) {
        void* const w = r.Get();
        if (!w || U::IndexOfChild(body, w) < 0) return false;
    }
    return true;
}

// One row: made, given the screen as its owner and its default and current key, and put in the area's body. The game's Construct
// runs when the area is attached, so the name and the key are written again after it.
bool MakeRow(size_t i, void* keybinds, void* body, const char** why) {
    void* const slot = CreateWidget(keybinds, L"uicomp_keybindSlot_C");
    if (!ExpectClass(slot, L"uicomp_keybindSlot_C", L"new Binds row", why)) return false;
    const char* const key = Defs()[i].row->row->key;
    const bool ok = FIO::WriteObjectProperty(slot, L"owner", keybinds) &&
                    FIO::WriteKeyProperty(slot, L"defaultKey", nullptr, FKeyOfToken(DefaultTokenOf(i), key)) &&
                    FIO::WriteKeyProperty(slot, L"data", L"key_", FKeyOfToken(TokenOf(i), key)) &&
                    FIO::WriteTextMember(slot, L"data", L"displayName_", Wide(LabelOf(i)).c_str()) &&
                    U::AddChild(body, slot);
    if (!ok) {
        *why = "a Binds row's fields could not be set or the row could not be attached";
        return false;
    }
    St().row[i].Set(slot);
    St().ownVis[i] = U::WidgetVisibility(slot).value_or(kSelfHitTestInvisible);
    return true;
}

}  // namespace

std::string DefaultKeyNameOf(size_t row) {
    const char* const name = KeyNameOfToken(DefaultTokenOf(row));
    return name ? name : "None";
}
const char* RowKeyOf(size_t row) { return Defs()[row].row->row->key; }

bool EnsureRows(void* keybinds, const char** why) {
    State& s = St();
    if (!ExpectClass(keybinds, L"ui_keybinds_C", L"Binds screen", why)) return false;
    void* const scroll = NS::DonorField(keybinds, L"ScrollBox_slots");
    if (!ExpectClass(scroll, L"ScrollBox", L"ScrollBox_slots", why)) return false;
    if (s.screen.Is(keybinds) && IsListedIn(scroll)) {
        for (size_t i = 0; i < kRowCount; ++i) ShowKey(i);   // listed already: only the values may have moved
        ShowShownRows();
        ShowStandingNotes();
        return true;
    }
    if (void* const old = s.area.Get()) U::RemoveChild(scroll, old);   // a half-listed area of this screen goes first
    s = State();
    Area a;
    if (!BeginArea(keybinds, L"EA_cat_misc", scroll, Wide(l10n::T(kHeader)), a, why)) return false;
    for (size_t i = 0; i < kRowCount; ++i)
        if (!MakeRow(i, keybinds, a.body, why)) {
            s = State();
            return false;
        }
    if (!EndArea(scroll, a, why)) {
        s = State();
        return false;
    }
    s.screen.Set(keybinds);
    s.scroll.Set(scroll);
    s.area.Set(a.area);
    s.body.Set(a.body);
    for (size_t i = 0; i < kRowCount; ++i) ShowKey(i);
    ShowShownRows();
    ShowStandingNotes();
    UE_LOGI("%s: binds: BUILT %zu key rows in the Binds screen %p", kTag, kRowCount, keybinds);
    return true;
}

void Relabel() {
    State& s = St();
    void* const area = s.area.Get();
    if (!area) return;
    if (void* const header = AreaHeader(area)) ue_wrap::engine::SetWidgetText(header, Wide(l10n::T(kHeader)).c_str());
    for (size_t i = 0; i < kRowCount; ++i)
        if (void* const slot = s.row[i].Get()) FIO::WriteTextMember(slot, L"data", L"displayName_", Wide(LabelOf(i)).c_str());
    ShowStandingNotes();   // each row's name, with the note that stands beside it
}

int RowOfSlot(void* slot) {
    const State& s = St();
    for (size_t i = 0; i < kRowCount; ++i)
        if (s.row[i].Is(slot)) return static_cast<int>(i);
    return -1;
}

void ApplyKey(size_t i, const std::string& keyName, bool fromCapture) {
    const Def& d = Defs()[i];
    const char* note = nullptr;
    std::string token;   // empty: the row holds no key
    if (keyName == "None" && !d.mayBeEmpty) {
        note = kNoteNeedsKey;
        UE_LOGI("%s: binds: no key given to %s: refused, it needs one", kTag, d.row->row->key);
    } else if (keyName != "None") {
        const int vk = VkOfKeyName(keyName);
        if (vk == 0) {
            note = kNoteUnusable;
            UE_LOGW("%s: binds: the key '%s' given to %s is not in the key table: refused", kTag, keyName.c_str(), d.row->row->key);
        } else if (fromCapture && vk == 0x1B) {
            note = kNoteEscape;
        } else if (NotForMouse(d.owner, vk)) {
            note = kNoteUnusable;
            UE_LOGI("%s: binds: the mouse button '%s' given to %s is refused: it takes keyboard keys", kTag, keyName.c_str(),
                    d.row->row->key);
        } else if (const char* holder = fromCapture && !g_noOwnedRefusal ? HolderOf(static_cast<uint16_t>(vk), d.owner)
                                                                          : nullptr) {
            note = kNoteOwned;
            UE_LOGI("%s: binds: the key '%s' given to %s is the mod's %s: refused", kTag, keyName.c_str(), d.row->row->key,
                    holder);
        } else {
            token = coop::input::key_token::TokenOfVk(vk);
        }
    }
    if (!note) {
        if (CF::SetValue(*d.row, token.c_str()) == CF::SetResult::Refused) {
            note = kNoteUnusable;
            UE_LOGW("%s: binds: the config refused '%s' for %s", kTag, token.c_str(), d.row->row->key);
        } else {
            UE_LOGI("%s: binds: %s is '%s' now (the game's key %s)", kTag, d.row->row->key, token.c_str(), keyName.c_str());
        }
    }
    ShowStandingNotes();   // a key that moved may free or take the ping's
    if (note) ShowName(i, note);
    ShowKey(i);
}

void ResetKeyOfPage(size_t i) {
    const Def& d = Defs()[i];
    // A row at its default is left as it is: a reset notifies every subscriber, changed or not.
    if (TokenOf(i) != DefaultTokenOf(i)) {
        CF::ResetValue(*d.row);
        UE_LOGI("%s: binds: %s is back to its default '%s'", kTag, d.row->row->key, TokenOf(i).c_str());
    }
    ShowStandingNotes();
    ShowKey(i);
}

void ResetKey(size_t i) {
    const Def& d = Defs()[i];
    const std::string def = DefaultTokenOf(i);
    const auto vk = static_cast<uint16_t>(coop::input::key_token::KeyOfToken(def));
    const char* const holder = TokenOf(i) != def && !g_noOwnedRefusal ? HolderOf(vk, d.owner) : nullptr;
    if (!holder) {
        ResetKeyOfPage(i);
        return;
    }
    UE_LOGI("%s: binds: %s is left as it is: its default '%s' is the mod's %s: refused", kTag, d.row->row->key, def.c_str(),
            holder);
    ShowStandingNotes();
    ShowName(i, kNoteOwned);
    ShowKey(i);
}

void EndCapture(void* slot) {
    calls::SetByte(NS::DonorField(slot, L"img_sel"), L"Widget", L"SetVisibility", L"InVisibility", kCollapsed);
    calls::SetByte(NS::DonorField(slot, L"canvas_v_res"), L"Widget", L"SetVisibility", L"InVisibility", kSelfHitTestInvisible);
    // The game's own call, a static of its input plugin.
    calls::Void(R::FindClassDefaultObject(L"LowEntryExtendedStandardLibrary"), L"LowEntryExtendedStandardLibrary",
                L"ClearAllUserFocus");
}

int IndexOfConfigRow(const coop::config_registry::Row* row) {
    for (size_t i = 0; i < kRowCount; ++i)
        if (Defs()[i].row->row == row) return static_cast<int>(i);
    return -1;
}

void RefreshShown() {
    if (!Listed()) return;
    ShowShownRows();
    ShowStandingNotes();
}

bool RowShown(size_t row) {
    const auto vis = U::WidgetVisibility(St().row[row].Get());
    return vis && *vis != kCollapsed;
}

void OnListRebuilt(void* keybinds) {
    const char* why = "";
    if (!EnsureRows(keybinds, &why)) UE_LOGE("%s: binds: the key rows were not listed again after the game's gen(): %s", kTag, why);
}

void* BindButton(size_t row) { return NS::DonorField(St().row[row].Get(), L"button_bind"); }
void* ResetButton(size_t row) { return NS::DonorField(St().row[row].Get(), L"button_reset"); }

bool ShownKey(size_t row, std::wstring& out) {
    void* const text = NS::DonorField(St().row[row].Get(), L"text_key");
    return text && calls::GetText(text, L"TextBlock", L"GetText", out);
}

bool ShownName(size_t row, std::wstring& out) {
    void* const text = NS::DonorField(St().row[row].Get(), L"text_name");
    return text && calls::GetText(text, L"TextBlock", L"GetText", out);
}

bool Listed() {
    void* const scroll = St().scroll.Get();
    return scroll && IsListedIn(scroll);
}
void* ScrollWidget() { return St().scroll.Get(); }
void* ScreenWidget() { return St().screen.Get(); }

}  // namespace ui::mod_settings::detail::binds

namespace ui::mod_settings {
void DevBindsNoOwnedRefusal(bool on) { detail::binds::g_noOwnedRefusal = on; }
void DevBindsCheatRowsStay(bool on) { detail::binds::g_cheatRowsStay = on; }
}  // namespace ui::mod_settings
