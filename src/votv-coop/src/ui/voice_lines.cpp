// ui/voice_lines.cpp -- see ui/voice_lines.h.

#include "ui/voice_lines.h"

#include "l10n/l10n.h"

#include "coop/config/config.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/roster.h"
#include "coop/player/roster_ledger.h"
#include "coop/text/utf8_codec.h"
#include "coop/voice/voice_chat.h"
#include "ui/native_screen.h"
#include "ui/native_surface.h"
#include "ui/pause_menu_state.h"
#include "ui/voice_icons.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_widget.h"
#include "ue_wrap/engine/umg_build.h"

#include <cstdint>
#include <cstdio>
#include <string>

namespace ui::voice_lines {
namespace {

namespace CF = coop::config;
namespace VC = coop::voice_chat;
namespace E  = ue_wrap::engine;
namespace U  = ue_wrap::umg;
namespace P  = ue_wrap::profile;
namespace NS = ui::native_screen;
namespace SF = ui::native_surface;
namespace VI = ui::voice_icons;

// One above the network lines (201), under every screen and dialog of ours (1000 and up).
constexpr int kViewportZ = 202;
constexpr int32_t kFontSize = 20;
constexpr float kShadowUnits = 1.5f;
constexpr float kIconUnits = 26.f;
constexpr float kIconGapUnits = 6.f;    // between the icon and its text
constexpr float kMarginUnits = 10.f;    // from the left edge, Slate units
constexpr float kBottomUnits = 150.f;   // from the bottom: the game's lower left box (ui_UI's HorizontalBox_105) is 140 high
constexpr uint8_t kCollapsed = 1, kHidden = 2, kHitTestInvisible = 3;   // ESlateVisibility
constexpr int kMaxRows = coop::players::kMaxPeers;         // every other player on the radio, and the own line
static_assert(kMaxRows <= 32, "Key::radio holds a bit per slot");

// The player's own line, none while there is nothing to say about his voice.
enum class Own : uint8_t { None, Muted, NoMic, ServerMuted, Whisper, Jammed, Radio, Talk };

// What a look reduces the voice to. The screen is written only when it changes.
struct Key {
    uint32_t radio = 0;      // the other players heard over the radio, a bit per slot
    Own      own = Own::None;
    bool     shown = false;  // connected, voice running, no pause menu

    bool Wanted() const { return shown && (radio != 0 || own != Own::None); }
    bool operator==(const Key& o) const { return radio == o.radio && own == o.own && shown == o.shown; }
};

// One line of the pool: built when first needed, collapsed while out of use.
struct Row {
    void* box = nullptr;
    void* image = nullptr;
    void* text = nullptr;
    void* texture = nullptr;  // what the image was last given
    std::wstring words;       // what the text block was last written
    bool up = false;
};

SF::Handle g_surface;
void* g_box = nullptr;          // the vertical box of the tree on the viewport; the rows are appended to it
Row g_rows[kMaxRows];           // pinned by the tree, so alive while its surface is held
int g_built = 0;
int g_up = 0;                   // lines standing
Key g_key;                      // the last look
bool g_stale = false;           // the screen does not show g_key, so the next tick writes whatever it reads
bool g_buildFailed = false;     // said once, and not tried again until no line is wanted

void ForgetTree() {
    g_surface = {};
    g_box = nullptr;
    for (Row& row : g_rows) row = Row{};
    g_built = 0;
    g_up = 0;
}

// native_surface released the surface (a level travel, the menu going): it is already hidden and unpinned.
void OnReleased() {
    ForgetTree();
    g_stale = true;
}

void TakeDown() {
    if (!g_surface.valid()) return;
    SF::Hide(g_surface);
    ForgetTree();
}

void Fail() {
    TakeDown();
    ForgetTree();
    g_buildFailed = true;
    UE_LOGW("voice_lines: the lines did not build or did not reach the viewport; they are tried again after the next "
            "time none is wanted");
}

// The tree on the viewport, empty. False with no viewport yet (asked again at the next tick) and on a failed build.
bool Show() {
    if (!SF::ViewportReady()) return false;
    void* const outer = E::GetWorldContext();   // the GameInstance
    if (!outer) return false;
    NS::CornerBox corner;
    if (NS::BuildCornerBox(outer, NS::Corner::LowerLeft, kMarginUnits, kBottomUnits, corner))
        g_surface = SF::Show(corner.root, kViewportZ, SF::Input::None, {nullptr, &OnReleased});
    if (!g_surface.valid()) {
        Fail();
        return false;
    }
    g_box = corner.box;
    // native_surface puts a root on the viewport as Visible, which would take the clicks under it; these lines take none.
    E::SetWidgetVisibility(corner.root, kHitTestInvisible);
    return true;
}

// The next row of the pool, appended to the box. It is put together whole first: Slate builds it, when the box takes it,
// from the values its widgets and slots hold then.
bool BuildRow(Row& row) {
    void* const box = NS::Spawn(L"HorizontalBox", g_box);
    void* const size = box ? NS::Spawn(L"SizeBox", box) : nullptr;
    void* const image = size ? NS::Spawn(L"Image", size) : nullptr;
    void* const text = image ? NS::Spawn(P::name::TextBlockClass, box) : nullptr;
    if (!text || !U::SetSizeBoxWidth(size, kIconUnits) || !U::SetSizeBoxHeight(size, kIconUnits) ||
        !U::SetImageTintRaw(image, NS::Text()) || !U::SetContent(size, image) ||
        !U::StyleTextBlock(text, kFontSize, NS::Text(), NS::kJustLeft, U::FontFace::Terminal) ||
        !U::SetTextShadow(text, kShadowUnits, kShadowUnits, NS::Black()) ||
        !NS::AddHFill(box, size, 0.f, NS::kFill, NS::kCenter))
        return false;
    void* const textSlot = NS::AddHFill(box, text, 0.f, NS::kFill, NS::kCenter);
    if (!textSlot) return false;
    NS::SetSlotPadding(textSlot, P::off::UHorizontalBoxSlot_Padding, kIconGapUnits, 0.f, 0.f, 0.f);
    E::SetWidgetVisibility(image, kHidden);
    E::SetWidgetVisibility(box, kCollapsed);
    if (!U::AddChild(g_box, box)) return false;
    row = Row{box, image, text};
    return true;
}

// Line `i` from the top says `utf8` beside `icon`. A block and an image are written only when what they show changed.
bool Put(int i, const char* utf8, VI::Icon icon) {
    if (i >= g_built) {
        if (!BuildRow(g_rows[i])) return false;
        g_built = i + 1;
    }
    Row& row = g_rows[i];
    std::wstring words = coop::text::FromUtf8Lossy(utf8);
    if (words != row.words) {
        E::SetWidgetText(row.text, words.c_str());
        row.words = std::move(words);
    }
    void* const texture = VI::Texture(icon);
    if (texture != row.texture) {   // a row is built with its image hidden: one with no texture draws a white square
        if (texture) U::SetImageTexture(row.image, texture);
        E::SetWidgetVisibility(row.image, texture ? kHitTestInvisible : kHidden);
        row.texture = texture;
    }
    if (!row.up) {
        E::SetWidgetVisibility(row.box, kHitTestInvisible);
        row.up = true;
    }
    return true;
}

const char* OwnText(Own own) {
    switch (own) {
        case Own::Muted:   return l10n::T("Your microphone is muted");
        case Own::NoMic:   return l10n::T("No microphone");
        case Own::ServerMuted: return l10n::T("You are muted: nobody hears you");
        case Own::Whisper: return l10n::T("You (whisper)");
        case Own::Jammed:  return l10n::T("Radio interference");
        case Own::Radio:   return l10n::T("You (radio)");
        case Own::Talk:    return l10n::T("You");
        case Own::None:    break;
    }
    return "";
}

VI::Icon OwnIcon(Own own) {
    switch (own) {
        case Own::Muted:
        case Own::NoMic:
        case Own::ServerMuted:
        case Own::Jammed:      return VI::Icon::Muted;   // nobody hears the player
        case Own::Radio:       return VI::Icon::Radio;
        default:               return VI::Icon::Talking;
    }
}

// The lines `key` wants, top to bottom. The names are looked up here, on a changed key only, so a nick changed in the
// middle of a radio burst shows at the next one.
bool Write(const Key& key) {
    int n = 0;
    if (key.radio) {
        coop::roster::Snapshot rs;
        coop::roster::GetSnapshot(rs);
        for (int slot = 0; slot < coop::players::kMaxPeers; ++slot) {
            if (!(key.radio & (1u << slot))) continue;
            const char* nick = nullptr;
            for (int i = 0; i < rs.count; ++i)
                if (rs.rows[i].slot == slot) nick = rs.rows[i].nick;
            char fallback[32];
            if (!nick || !nick[0]) {
                std::snprintf(fallback, sizeof(fallback), "%s %d", l10n::T("Player"), slot + 1);
                nick = fallback;
            }
            char line[256];
            l10n::Fmt(line, sizeof(line), l10n::T("%s (radio)"), nick);
            if (!Put(n++, line, VI::Icon::Radio)) return false;
        }
    }
    if (key.own != Own::None && !Put(n++, OwnText(key.own), OwnIcon(key.own))) return false;
    for (int i = n; i < g_built; ++i) {
        if (!g_rows[i].up) continue;
        E::SetWidgetVisibility(g_rows[i].box, kCollapsed);
        g_rows[i].up = false;
    }
    g_up = n;
    return true;
}

// Whether the host muted this player on this server: the roster's flag for the local slot.
bool OwnRowMuted() {
    return coop::roster_ledger::Get(coop::players::Registry::Get().LocalPeerId()).mutedOnServer;
}

Own OwnNow() {
    if (VC::Muted()) return Own::Muted;
    if (VC::TalkKeyHeldWithoutMicrophone()) return Own::NoMic;
    Own talking = Own::None;
    switch (VC::LocalHudIcon()) {
        case VC::VoiceIcon::Whispering: talking = Own::Whisper; break;
        case VC::VoiceIcon::Radio:      talking = VC::RadioJammed() ? Own::Jammed : Own::Radio; break;
        case VC::VoiceIcon::Talking:    talking = Own::Talk; break;
        default:                        return Own::None;
    }
    // A muted player's client still captures and sends; the host drops the frames, so the line says nobody hears.
    return OwnRowMuted() ? Own::ServerMuted : talking;
}

// [dev] The red arm of coop/dev/voice_lines_drill: a line a voice raised stays after the voice stops. Read once.
Own RedKept(Own now, Own before) {
    static const bool red = CF::ResolveEnum(::coop::config_registry::rows::voice_lines_drill) == "red";
    const bool voice = before == Own::Talk || before == Own::Whisper || before == Own::Radio || before == Own::Jammed ||
                       before == Own::ServerMuted;
    return red && now == Own::None && voice ? before : now;
}

Key Read(const coop::net::Session* session) {
    Key key;
    key.shown = session && session->running() && session->connected() && !ui::pause_menu_state::IsPauseMenuOpen() &&
                VC::Enabled();
    for (int slot = 0; slot < coop::players::kMaxPeers; ++slot)
        if (VC::HeardOnRadio(slot)) key.radio |= 1u << slot;
    key.own = OwnNow();
    return key;
}

}  // namespace

void Tick(const coop::net::Session* session) {
    // Read each tick: the talking and radio flags are the audio threads' atomics and fall on a clock, and nothing
    // announces them.
    Key key = Read(session);
    key.own = RedKept(key.own, g_key.own);
    if (!g_stale && key == g_key) return;
    g_stale = false;
    g_key = key;

    if (!key.Wanted()) {
        g_buildFailed = false;
        // Between two voices the box stays up with its lines collapsed, so a talk key's press builds nothing.
        if (key.shown && g_surface.valid()) Write(key);
        else TakeDown();
        return;
    }
    if (g_buildFailed) return;
    if (!g_surface.valid() && !Show()) {
        g_stale = !g_buildFailed;   // no viewport yet
        return;
    }
    if (!Write(key)) Fail();
}

void OnLanguageChanged() { g_stale = true; }

View Look() {
    View view{};
    view.shown = g_up > 0 && SF::IsShown(g_surface);
    view.rows = g_up;
    for (int i = 0; i < g_up; ++i) {
        view.text[i] = g_rows[i].text;
        view.icon[i] = g_rows[i].image;
    }
    return view;
}

}  // namespace ui::voice_lines
