// ui/pause_players/pause_players_rights.cpp -- see ui/pause_players/pause_players_rights.h.
//
// A check shows the answer in force, read by the player's id (coop/permissions/rights_view), and a press asks for the
// other one through `mv user <who> rights`, so it is stored and logged as a typed command is. The command's replies are
// gathered and one line says the outcome: our own words when the store reads as asked, else the reply that says why. The
// cheats line is no node check: its button keeps the host's own entry ("As in Settings", "Allowed", "Not allowed") and
// what is in force where the two differ (coop/cheats/cheat_rights). MTA's admin panel is the same shape: a list of what
// an account may do, each a switch.

#include "ui/pause_players/pause_players_rights.h"

#include "coop/cheats/cheat_rights.h"
#include "coop/cheats/world_cheats.h"
#include "coop/commands/command_sync.h"
#include "coop/config/config_registry.h"
#include "coop/permissions/permission_host.h"
#include "coop/permissions/rights_lines.h"
#include "coop/text/utf8_codec.h"
#include "l10n/l10n.h"
#include "ui/mod_settings/mod_settings.h"
#include "ui/mod_settings/mod_settings_calls.h"
#include "ui/native_screen.h"
#include "ui/native_screen_rows.h"
#include "ui/native_window_frame.h"
#include "ui/pause_players/pause_players.h"
#include "ui/pause_players/pause_players_cache.h"
#include "ui/pause_players/pause_players_dev.h"
#include "ui/pause_players/pause_players_kit.h"
#include "ui/pause_players/pause_players_model.h"
#include "ui/pause_players/pause_players_sizes.h"
#include "ui/pause_players/pause_players_state.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine_widget.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_click.h"
#include "ue_wrap/engine/widget_state.h"

#include <cstdint>
#include <iterator>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace ui::pause_players::rights_block {
namespace {

namespace CR = coop::cheats::rights;
namespace G  = coop::permissions::grants;
namespace PH = coop::permissions::host;
namespace R  = coop::permissions::rights;
namespace V  = coop::permissions::rights_view;
namespace E  = ue_wrap::engine;
namespace M  = ui::pause_players::model;
namespace NS = ui::native_screen;
namespace NR = ui::native_screen_rows;
namespace P  = ue_wrap::profile;
namespace U  = ue_wrap::umg;
namespace WC = ue_wrap::widget_click;

constexpr size_t kLines = std::size(R::kLines);
constexpr float kLineH = 32.f;       // a line of the two columns
constexpr float kCheckSidePx = 24.f;
constexpr float kColumnGapPx = 6.f;
constexpr float kCheatsButtonW = 320.f;  // holds the longest answer with its "(now: ...)" whole
constexpr uint8_t kShownVis = 4, kCollapsed = 1, kVisible = 0;

std::wstring Wide(const char* utf8) { return coop::text::FromUtf8Lossy(utf8); }

struct Line {
    void* button = nullptr;
    void* image = nullptr;
    void* onMark = nullptr;   // the "(?)" shown while the player holds the right
    void* offMark = nullptr;  // and while he does not; either may be absent
    int   held = -1, onVis = -1, offVis = -1;
};

struct Block {
    void* root = nullptr;
    void* head = nullptr;
    void* body = nullptr;
    void* broken = nullptr;
    void* brokenText = nullptr;
    Line  lines[kLines];
    void* cheatsBox = nullptr;
    void* cheats = nullptr;
    void* run = nullptr;
    void* clear = nullptr;
    void (*repaint)() = nullptr;

    bool   has = false;  // a target stands
    Target target;
    std::string armed;   // the id the first press of the run button was made for

    // What the widgets hold, and the answers they were painted from.
    int rootVis = -1, bodyVis = -1, brokenVis = -1, cheatsVis = -1, runOn = -1, clearOn = -1, cheatsKey = -1;
    std::optional<std::wstring> headText, brokenSaid;
    std::string paintedId;
    uint64_t revision = 0;
    uint32_t moves = 0;
    int64_t expiry = 0;  // the second past which a painted answer changes by itself, 0 for none
    V::Lines view{};
    CR::PlayerRight cheat;
};

Block g_blocks[2];
uint64_t g_seenRevision = 0;
uint32_t g_seenMoves = 0;

Block& Of(Place place) { return g_blocks[static_cast<int>(place)]; }

// ---- the cheats button's words ----------------------------------------------------------------------------------------

enum class Now : uint8_t { AsShown, Allowed, NotAllowed };

Now NowOf(const CR::PlayerRight& r) {
    if (r.inForce.sandboxMenu == r.ofEntry.sandboxMenu && r.inForce.cheats == r.ofEntry.cheats) return Now::AsShown;
    return (r.inForce.sandboxMenu || r.inForce.cheats) ? Now::Allowed : Now::NotAllowed;
}

const char* AnswerText(G::OwnAnswer a) {
    switch (a) {
    case G::OwnAnswer::Allowed: return l10n::T("Allowed");
    case G::OwnAnswer::Denied:  return l10n::T("Not allowed");
    default:                    return l10n::T("As in Settings");
    }
}

std::wstring CheatsText(const CR::PlayerRight& r) {
    const char* const entry = AnswerText(r.entry);
    const Now now = NowOf(r);
    if (now == Now::AsShown) return Wide(entry);
    char line[192];
    const int n = now == Now::Allowed ? l10n::Fmt(line, sizeof(line), l10n::T("%s (now: allowed)"), entry)
                                      : l10n::Fmt(line, sizeof(line), l10n::T("%s (now: not allowed)"), entry);
    return Wide(n < 0 ? entry : line);
}

// ---- painting --------------------------------------------------------------------------------------------------------

bool OwnYes(const Block& b) {
    if (b.cheat.entry == G::OwnAnswer::Allowed) return true;
    for (const V::State& s : b.view)
        if (s.own == G::OwnAnswer::Allowed) return true;
    return false;
}

bool RunsAll(const V::Lines& view) {
    for (size_t i = 0; i < kLines; ++i)
        if (R::kLines[i].inRun && !view[i].inForce) return false;
    return true;
}

void PutEnabled(void* button, int& held, bool on) {
    if (held != (on ? 1 : 0) && U::SetWidgetEnabled(button, on)) held = on ? 1 : 0;
}

// A timed entry of the painted player has run out since the paint. The store announces no change for it, so the clock
// is compared with the second kept at the paint.
bool Lapsed(const Block& b) { return b.expiry != 0 && PH::NowSeconds() > b.expiry; }

// Why none of the store is in force.
const char* ShutText() {
    switch (PH::StoreSealed()) {
    case PH::Sealed::Unanswered:
        return l10n::T("The rights of this server are not in use until you answer the question about them, so nothing "
                       "is given.");
    case PH::Sealed::OldCopy:
        return l10n::T("The rights here are an old copy, from the mod's folder, so nothing is given.");
    case PH::Sealed::No: break;
    }
    return l10n::T("The rights file cannot be read, so nothing is given.");
}

// The block's widgets from the store, read only when the player or the permission answers moved or one of them ran out.
void Paint(Block& b) {
    char text[256];
    if (l10n::Fmt(text, sizeof(text), l10n::T("What %s may do in your game"), b.target.name.c_str()) >= 0)
        cache::PutText(b.head, b.headText, Wide(text));
    cache::PutVisible(b.root, b.rootVis, kShownVis);
    const uint64_t revision = PH::Revision();
    const uint32_t moves = CR::Moves();
    const bool same = b.paintedId == b.target.id;
    if (same && b.revision == revision && b.moves == moves && !Lapsed(b)) return;
    if (same && dev::Red("rights_block_stale")) return;   // the drill's red: the block does not read the store again
    b.paintedId = b.target.id;
    b.revision = revision;
    b.moves = moves;
    b.expiry = PH::NextExpiry(b.target.id);
    const bool broken = PH::StoreBroken();
    cache::PutVisible(b.body, b.bodyVis, broken ? kCollapsed : kShownVis);
    cache::PutVisible(b.broken, b.brokenVis, broken ? kShownVis : kCollapsed);
    if (broken) {
        cache::PutText(b.brokenText, b.brokenSaid, Wide(ShutText()));
        return;
    }
    b.view = PH::RightsOf(b.target.id);
    for (size_t i = 0; i < kLines; ++i) {
        Line& line = b.lines[i];
        if (!line.button) continue;
        const bool on = b.view[i].inForce;
        if (line.held != (on ? 1 : 0)) {
            NR::SetCheck(line.image, on);
            line.held = on ? 1 : 0;
        }
        if (line.onMark) cache::PutVisible(line.onMark, line.onVis, on ? kVisible : kCollapsed);
        if (line.offMark) cache::PutVisible(line.offMark, line.offVis, on ? kCollapsed : kVisible);
    }
    b.cheat = CR::PlayerRight{};
    // With cheats off the row stands only where the Settings page keeps it: in a Sandbox game, for the Sandbox menu.
    const bool cheats = CR::ReadPlayerRight(b.target.id, b.cheat) &&
                        ui::mod_settings::CheatRowShown(coop::config_registry::rows::net_allow_player_cheats.row,
                                                        coop::cheats::world_cheats::On());
    cache::PutVisible(b.cheatsBox, b.cheatsVis, cheats ? kShownVis : kCollapsed);
    const int key = static_cast<int>(b.cheat.entry) * 3 + static_cast<int>(NowOf(b.cheat));
    if (cheats && b.cheatsKey != key) {
        NR::SetValueText(b.cheats, CheatsText(b.cheat).c_str());
        b.cheatsKey = key;
    }
    PutEnabled(b.run, b.runOn, !RunsAll(b.view));
    PutEnabled(b.clear, b.clearOn, OwnYes(b));
}

// ---- the presses -----------------------------------------------------------------------------------------------------

enum class What : uint8_t { Line, Run, Clear, Cheats };

// The press whose command is on its way.
struct Asked {
    Place       place = Place::Seat;
    What        what = What::Line;
    Target      target;
    size_t      line = 0;
    bool        want = false;                              // a line's press
    G::OwnAnswer cheats = G::OwnAnswer::Unset;             // the cheats button's
};
Asked g_asked;
std::vector<std::string> g_replies;

void Gather(std::string_view line) { g_replies.emplace_back(line); }

// Whether the store now reads as the press asked; `own` is said in our words.
bool ReadsAsAsked(const Asked& a, std::wstring& own) {
    if (PH::StoreBroken()) return false;
    const V::Lines view = PH::RightsOf(a.target.id);
    CR::PlayerRight cheat;
    const bool haveCheat = CR::ReadPlayerRight(a.target.id, cheat);
    const char* const name = a.target.name.c_str();
    char said[320];
    int n = -1;
    switch (a.what) {
    case What::Line: {
        if (view[a.line].inForce != a.want) return false;
        const char* const label = l10n::T(R::kLines[a.line].label);
        n = a.want ? l10n::Fmt(said, sizeof(said), l10n::T("%1$s: %2$s: yes"), name, label)
                   : l10n::Fmt(said, sizeof(said), l10n::T("%1$s: %2$s: no"), name, label);
        break;
    }
    case What::Run:
        if (!RunsAll(view)) return false;
        n = l10n::Fmt(said, sizeof(said), l10n::T("%s now helps run the game."), name);
        break;
    case What::Clear: {
        bool yes = haveCheat && cheat.entry == G::OwnAnswer::Allowed;
        for (const V::State& s : view) yes = yes || s.own == G::OwnAnswer::Allowed;
        if (yes) return false;
        // The entry went, and a group, a wildcard or a bound entry may still give the cheats.
        n = haveCheat && NowOf(cheat) == Now::Allowed
                ? l10n::Fmt(said, sizeof(said), l10n::T("Taken back what you gave %s, who may still use cheats: the "
                                                        "permission files allow it."), name)
                : l10n::Fmt(said, sizeof(said), l10n::T("Taken back what you gave %s."), name);
        break;
    }
    case What::Cheats:
        if (!haveCheat || cheat.entry != a.cheats) return false;
        n = a.cheats == G::OwnAnswer::Allowed
                ? l10n::Fmt(said, sizeof(said), l10n::T("You let %s use the Sandbox menu and cheats."), name)
            : a.cheats == G::OwnAnswer::Denied
                ? l10n::Fmt(said, sizeof(said), l10n::T("You do not let %s use the Sandbox menu and cheats."), name)
                : l10n::Fmt(said, sizeof(said), l10n::T("Your setting for players' cheats now decides for %s."), name);
        break;
    }
    own = n < 0 ? std::wstring() : Wide(said);
    return true;
}

// Posted behind the command's line: every reply it made has been gathered.
void Finish() {
    if (!page_state::PageShown()) return;
    std::wstring own;
    if (ReadsAsAsked(g_asked, own)) {
        // A take-back removes the permanent entries alone: what something else still gives is said in the command's own
        // lines, and then the page does not say "Taken back".
        const std::string left = g_asked.what == What::Clear ? V::OtherReplies(g_replies) : std::string();
        detail::ShowReply(left.empty() ? own : Wide(left.c_str()));
        return;
    }
    const std::string_view other = V::OtherReply(g_replies);
    detail::ShowReply(other.empty()
                          ? Wide(l10n::T("A timed line in the permission files decides this."))
                          : coop::command_sync::Worded(other, Wide(std::string(other).c_str())));
}

// `words` follows "rights": the line's token and its word, or "run" or "clear".
void Ask(const Asked& asked, const std::string& words) {
    g_asked = asked;
    g_replies.clear();
    detail::ShowReply(L"");
    const std::string who = asked.target.playerNo ? "#" + std::to_string(asked.target.playerNo) : asked.target.id;
    const std::string line = "mv user " + who + " rights " + words;
    // The cheats button's red: no sink, so the command's own line stands on the reply line.
    if (asked.what == What::Cheats && dev::Red("rightsaid")) {
        coop::command_sync::Submit(line);
        return;
    }
    coop::command_sync::Submit(line, &Gather);
    ue_wrap::game_thread::Post(&Finish);
}

// The block holding `widget` among `member`s, or null.
Block* BlockOf(void* widget, void* Block::*member) {
    for (Block& b : g_blocks)
        if (b.has && b.*member == widget) return &b;
    return nullptr;
}

Place PlaceOf(const Block& b) { return &b == &g_blocks[0] ? Place::Seat : Place::Record; }

void OnCheck(void* widget, void*) {
    if (!page_state::PageShown()) return;
    for (Block& b : g_blocks) {
        if (!b.has) continue;
        for (size_t i = 0; i < kLines; ++i) {
            if (b.lines[i].button != widget) continue;
            detail::DropArm();   // another press
            const V::State& s = b.view[i];
            Asked a{PlaceOf(b), What::Line, b.target, i, !s.inForce};
            Ask(a, std::string(R::kLines[i].token) + " " + V::PressWord(s.inForce, s.without));
            return;
        }
    }
}

void OnCheats(void* widget, void*) {
    if (!page_state::PageShown()) return;
    Block* const b = BlockOf(widget, &Block::cheats);
    if (!b) return;
    detail::DropArm();
    // As in Settings -> Allowed -> Not allowed -> As in Settings.
    Asked a{PlaceOf(*b), What::Cheats, b->target};
    const char* word = "default";
    if (b->cheat.entry == G::OwnAnswer::Unset) {
        a.cheats = G::OwnAnswer::Allowed;
        word = "yes";
    } else if (b->cheat.entry == G::OwnAnswer::Allowed) {
        a.cheats = G::OwnAnswer::Denied;
        word = "no";
    }
    Ask(a, std::string("cheats ") + word);
}

void RunArmOff() {
    for (Block& b : g_blocks) {
        if (b.armed.empty()) continue;
        b.armed.clear();
        b.repaint();   // the note under the block says the press is off
    }
}

// The first press arms and shows what it gives; the second asks, as the crematorium's button does.
void OnRun(void* widget, void*) {
    if (!page_state::PageShown()) return;
    Block* const b = BlockOf(widget, &Block::run);
    if (!b) return;
    const bool wasArmed = b->armed == b->target.id;
    detail::DropArm();   // drops an arm of either block, this one too
    detail::ShowReply(L"");
    if (!wasArmed) {
        b->armed = b->target.id;
        detail::HoldArm(&RunArmOff);
        b->repaint();
        return;
    }
    Ask(Asked{PlaceOf(*b), What::Run, b->target}, "run");
}

void OnClear(void* widget, void*) {
    if (!page_state::PageShown()) return;
    Block* const b = BlockOf(widget, &Block::clear);
    if (!b) return;
    detail::DropArm();
    Ask(Asked{PlaceOf(*b), What::Clear, b->target}, "clear");
}

// ---- building --------------------------------------------------------------------------------------------------------

void* HelpMark(void* hbox, const std::string& help) {
    void* const mark = ui::native_window_frame::AddHelpMark(hbox, help);
    if (mark) E::SetWidgetVisibility(mark, kCollapsed);
    return mark;
}

bool BuildLine(Block& b, void* column, size_t i) {
    const R::Line& line = R::kLines[i];
    Line& out = b.lines[i];
    void* const sized = NS::Spawn(L"SizeBox", column);
    void* const frame = sized ? NS::AddFramedBox(sized, NS::RowBg(), sizes::kRingPx) : nullptr;
    void* const hb = frame ? NS::Spawn(L"HorizontalBox", frame) : nullptr;
    if (!hb) return false;
    if (void* s = U::AddChild(frame, hb)) {
        U::SetSlotAlign(s, P::off::UOverlaySlot_HAlign, P::off::UOverlaySlot_VAlign, NS::kFill, NS::kCenter);
        NS::SetSlotPadding(s, P::off::UOverlaySlot_Padding, 8.f, 0.f, 2.f, 0.f);
    }
    U::SetSizeBoxHeight(sized, kLineH);
    U::SetContent(sized, frame);
    if (void* s = U::AddChild(column, sized)) NS::SetSlotPadding(s, P::off::UVerticalBoxSlot_Padding, 0.f, 0.f, 0.f, 2.f);
    // The label takes what the mark and the check leave and is cut at its edge, so both stay inside a narrow column.
    if (!NS::AddText(hb, Wide(l10n::T(line.label)).c_str(), 12, NS::Text(), NS::kJustLeft, 1.f)) return false;
    const std::string on = line.hover ? l10n::T(line.hover) : "";
    std::string off = on;
    if (line.offHover) off += (off.empty() ? "" : "\n") + std::string(l10n::T(line.offHover));
    if (on != off) {
        if (!on.empty()) out.onMark = HelpMark(hb, on);
        out.offMark = HelpMark(hb, off);
    } else if (!on.empty()) {
        // One hover for both answers: the mark always stands, and the painting leaves it alone.
        if (void* const mark = HelpMark(hb, on)) E::SetWidgetVisibility(mark, kVisible);
    }
    NR::Row row;
    row.controls = hb;
    out.button = NR::BuildCheckButton(row, &out.image);
    if (!out.button || !WC::BindClicked(out.button, &OnCheck)) return false;
    if (void* const box = U::WidgetParent(out.button)) {
        U::SetSizeBoxWidth(box, kCheckSidePx);
        U::SetSizeBoxHeight(box, kCheckSidePx);
    }
    return true;
}

bool BuildColumns(Block& b, void* body) {
    void* const cols = NS::Spawn(L"HorizontalBox", body);
    void* const left = cols ? NS::Spawn(L"VerticalBox", cols) : nullptr;
    void* const right = cols ? NS::Spawn(L"VerticalBox", cols) : nullptr;
    if (!left || !right) return false;
    NS::AddVFill(body, cols, 0.f, NS::kFill, NS::kTop);
    NS::AddHFill(cols, left, 1.f, NS::kFill, NS::kTop);
    if (void* s = NS::AddHFill(cols, right, 1.f, NS::kFill, NS::kTop))
        NS::SetSlotPadding(s, P::off::UHorizontalBoxSlot_Padding, kColumnGapPx, 0.f, 0.f, 0.f);
    // Two groups stand in the right column, so the two are about as long and the panel is no longer than the list beside it.
    struct Group {
        void* box;
        const char* title;
        R::Part first, second;
    };
    const Group groups[] = {{left, l10n::T("Running the game"), R::Part::Moderation, R::Part::Together},
                            {right, l10n::T("In the world"), R::Part::World, R::Part::World},
                            {right, l10n::T("Co-op rules"), R::Part::Rules, R::Part::Rules}};
    for (const Group& g : groups) {
        void* const title = NS::AddText(g.box, Wide(g.title).c_str(), 12, NS::Accent(), NS::kJustLeft, 0.f);
        if (!title) return false;
        NS::SetSlotPadding(NS::SlotOf(title), P::off::UVerticalBoxSlot_Padding, 8.f, 2.f, 0.f, 2.f);
        for (size_t i = 0; i < kLines; ++i) {
            const R::Part part = R::kLines[i].part;
            if ((part == g.first || part == g.second) && !BuildLine(b, g.box, i)) return false;
        }
    }
    return true;
}

bool BuildCheatsRow(Block& b, void* body) {
    void* const hb = kit::FramedRow(body, NS::RowBg(), &b.cheatsBox);
    if (!hb || !NS::AddText(hb, Wide(l10n::T("Sandbox menu and cheats")).c_str(), 12, NS::Text(), NS::kJustLeft, 1.f))
        return false;
    NR::Row row;
    row.controls = hb;
    b.cheats = NR::BuildValueButton(row, Wide(AnswerText(G::OwnAnswer::Unset)).c_str(), kCheatsButtonW);
    return b.cheats && WC::BindClicked(b.cheats, &OnCheats);
}

bool BuildButtons(Block& b, void* body, void* donorBtn) {
    void* const row = NS::Spawn(L"HorizontalBox", body);
    if (!row) return false;
    NS::AddVFill(body, row, 0.f, NS::kFill, NS::kTop);
    void *runBox = nullptr, *clearBox = nullptr;
    b.run = kit::HalfButton(row, donorBtn, Wide(l10n::T("Let them run the game")).c_str(), false, &runBox);
    b.clear = b.run ? kit::HalfButton(row, donorBtn, Wide(l10n::T("Take back what I gave")).c_str(), true, &clearBox)
                    : nullptr;
    if (!b.clear || !WC::BindClicked(b.run, &OnRun) || !WC::BindClicked(b.clear, &OnClear)) return false;
    // The tooltip's FText is kept on purpose (ue_wrap/core/ftext_utils.cpp), one per built block.
    if (!E::SetWidgetToolTip(b.clear, Wide(l10n::T("Takes back what you gave this player for good, here, cheats too. "
                                                   "Timed, context and wildcard entries stay, and so does a no."))
                                          .c_str()))
        UE_LOGW("pause_players: the take-back button's tooltip did not set");
    return true;
}

}  // namespace

bool Build(Place place, void* column, void* donorBtn, void (*repaint)()) {
    Block& b = Of(place);
    b = Block{};
    b.repaint = repaint;
    void* const root = NS::Spawn(L"VerticalBox", column);
    if (!root) return false;
    if (void* s = NS::AddVFill(column, root, 0.f, NS::kFill, NS::kTop))
        NS::SetSlotPadding(s, P::off::UVerticalBoxSlot_Padding, 0.f, 6.f, 0.f, 0.f);
    E::SetWidgetVisibility(root, kCollapsed);
    void* headFrame = nullptr;
    void* const headHb = kit::FramedRow(root, NS::RowBg(), &headFrame);
    b.head = headHb ? NS::AddText(headHb, L"", 12, NS::Accent(), NS::kJustLeft, 1.f) : nullptr;
    void* const body = b.head ? NS::Spawn(L"VerticalBox", root) : nullptr;
    if (!body) return false;
    NS::AddVFill(root, body, 0.f, NS::kFill, NS::kTop);
    void* brokenFrame = nullptr;
    void* const brokenHb = kit::FramedRow(root, NS::RowBg(), &brokenFrame);
    void* const brokenText =
        brokenHb ? NS::AddText(brokenHb, Wide(l10n::T("The rights file cannot be read, so nothing is given.")).c_str(), 12,
                               NS::Bad(), NS::kJustLeft, 1.f)
                 : nullptr;
    if (!brokenText) return false;
    U::SetAutoWrapText(brokenText, true);
    E::SetWidgetVisibility(brokenFrame, kCollapsed);
    b.body = body;
    b.broken = brokenFrame;
    b.brokenText = brokenText;
    if (!BuildColumns(b, body) || !BuildCheatsRow(b, body) || !BuildButtons(b, body, donorBtn)) {
        UE_LOGE("pause_players: the rights block did not build or bind");
        return false;
    }
    b.root = root;
    return true;
}

void Show(Place place, const Target* target) {
    Block& b = Of(place);
    if (!b.root) return;
    if (!target) {
        b.has = false;
        b.armed.clear();
        cache::PutVisible(b.root, b.rootVis, kCollapsed);
        return;
    }
    if (!b.has || b.target.id != target->id) b.armed.clear();
    b.has = true;
    b.target = *target;
    Paint(b);
}

bool Follow() {
    if (!M::ViewerIsHost()) return false;
    const uint64_t revision = PH::Revision();
    const uint32_t moves = CR::Moves();
    bool lapsed = false;
    for (const Block& b : g_blocks) lapsed = lapsed || (b.has && Lapsed(b));
    if (revision == g_seenRevision && moves == g_seenMoves && !lapsed) return false;
    g_seenRevision = revision;
    g_seenMoves = moves;
    for (Block& b : g_blocks)
        if (b.has) Paint(b);
    return true;
}

std::wstring Note(Place place) {
    const Block& b = Of(place);
    if (!b.has || b.brokenVis == kShownVis) return {};
    if (!b.armed.empty())
        return Wide(l10n::T("Gives: kick, ban, mute, send to the crematorium, bring. You stay out of their reach. "
                            "Press again to give."));
    return Wide(l10n::T("What you give here holds for this player on your server until you take it back."));
}

void Forget(Place place) {
    Block& b = Of(place);
    for (const Line& line : b.lines)
        if (line.button) WC::Unbind(line.button);
    for (void* button : {b.cheats, b.run, b.clear})
        if (button) WC::Unbind(button);
    b = Block{};
}

}  // namespace ui::pause_players::rights_block

// [dev] What the drill reads and aims at in the block (ui/pause_players/pause_players_dev.h).
namespace ui::pause_players::dev {
namespace {

namespace RB = ui::pause_players::rights_block;

const RB::Block& BlockAt(bool records) { return RB::g_blocks[records ? 1 : 0]; }

bool Shown(const RB::Block& b) { return b.has && b.rootVis == RB::kShownVis; }

const RB::Line* LineAt(bool records, const char* token) {
    const coop::permissions::rights::Line* const line = coop::permissions::rights::Find(token);
    if (!line) return nullptr;
    return &BlockAt(records).lines[line - coop::permissions::rights::kLines];
}

}  // namespace

std::wstring RightsHead(bool records) {
    const RB::Block& b = BlockAt(records);
    return Shown(b) && b.headText ? *b.headText : std::wstring();
}

void* RightsCheck(bool records, const char* token) {
    const RB::Line* const line = LineAt(records, token);
    return line && Shown(BlockAt(records)) && BlockAt(records).bodyVis == RB::kShownVis ? line->button : nullptr;
}

bool RightsChecked(bool records, const char* token) {
    const RB::Line* const line = LineAt(records, token);
    return line && ui::native_screen_rows::CheckShowsOn(line->image);
}

void* RightsCheatsButton(bool records) {
    const RB::Block& b = BlockAt(records);
    return Shown(b) && b.cheatsVis == RB::kShownVis ? b.cheats : nullptr;
}

std::wstring RightsCheatsText(bool records) {
    std::wstring out;
    if (void* const button = RightsCheatsButton(records))
        if (void* const text = ui::native_screen_rows::ValueTextBlock(button))
            ui::mod_settings::calls::GetText(text, L"TextBlock", L"GetText", out);
    return out;
}

std::wstring RightsCheatsAnswer(coop::permissions::grants::OwnAnswer answer) {
    return RB::Wide(RB::AnswerText(answer));
}

void* RightsRunButton(bool records) {
    const RB::Block& b = BlockAt(records);
    return Shown(b) && b.bodyVis == RB::kShownVis ? b.run : nullptr;
}

void* RightsClearButton(bool records) {
    const RB::Block& b = BlockAt(records);
    return Shown(b) && b.bodyVis == RB::kShownVis ? b.clear : nullptr;
}

}  // namespace ui::pause_players::dev
