<!-- audit: design-doc -->
# The game's widget style

The house style every native Multivoid screen must match, measured from eleven captures of the
game's own menus rather than judged by eye. This governs the native UMG surfaces (the server
browser, the Host this game window, the menu inject, anything built into the game's menu switcher). Read it
before building or restyling any native screen, and before picking a colour, a border or a hover treatment by eye.

## In one sentence

The game's menus are bordered charcoal boxes with monospace text, where colour carries meaning:
white says content, orange says this is a thing you interact with, yellow says your cursor is
here, red says this is destructive, and a dark amber fill says this row is selected. A screen of ours
that is flat, borderless and cyan is wrong.

## The measured palette `[V]`

Sampled with a dominant-colour histogram over small patches for fills and over glyph bodies for
text, so the values are the colours the game paints and not the antialiasing between two of them.

### Surfaces

| Role | Value | Where measured |
|---|---|---|
| window fill | `#1A1A1A` | the settings window body |
| window and panel frame | not a colour: the material `inst_uiBorder`, see the frame section | the settings window frame |
| row fill, normal | `#313131` | section rows; unselected save rows |
| row fill, alternate or inset cell | `#404040` | setting rows and keybind value cells |
| row fill, selected | `#4A2205` | the selected row (dark amber, as the main-branch browser selected; the game's own expanded save slot is `#400040`) |
| destructive control fill | `#400000` | the keybind reset buttons |
| text input fill | `#000000` | the search box |
| scrollbar thumb | `#D4D4D4` | the settings scrollbar |
| checkbox fill when on | `#C66200` | a settings checkbox |

The arithmetic is deliberate: the three greys are a clean ramp. This is a designed palette, not an accumulation; a value
on neither this list nor the Metrics section (which adds the button label `#FF8900`, the divider
`#7C7C7C`, the sub-section `#FFAA00` and the brush tints) is a mistake.

The native screens of the mod (`ui/native_screen`) paint a darker variant of this table: window
`#161618`, row `#242426`, selected row `#4A2205`, hover `#FFBC00`, emphasis `#FFAA00`, red `#FF3030`
and the black fill `#0C0C0E`, tuned by eye. That variant is retired: the kit paints the game's own brushes and the values on this page.

### Text

| Role | Value |
|---|---|
| body and labels, idle | `#FFFFFF` |
| section header, an in-row button, an interactive label | `#FF7C00`, the load-bearing accent |
| a standalone button's label | `#FF8900` |
| a value (a number beside a slider, a name box) | `#FFBC00` |
| hover | `#FFFF00`, the whole hover treatment |
| a caution action | `#FFFF00` |
| a destructive action | `#FF0000` |

Facts on a pick-list card carry their own colours: the save slots paint a file size `#00FFFF`
and the day number `#00FF00` (`uicomp_saveSlot`). Those are fact colours inside a card, not
accents: the mod's coop cyan as an identity colour (a menu item, a title) appears in no menu; see
the decisions below.

## Structure `[V]`

This section describes the Settings shape; a pick list differs where Metrics says.

Every panel in every capture is the same object: a framed box with sharp corners; a centred white
title, larger than body text, on its own framed strip; rows of white label on the left and the
interactive part right-aligned in its own inset cell; the scrollbar inside the frame; a footer
with Back at the bottom left and the confirming or destructive actions at the bottom right (the Footer below).

1. Everything is boxed: windows, header strips, rows, value cells, buttons, description panes.
   No free-floating text anywhere.
2. Sharp corners, no rounding.
3. Monospace throughout, the game's `font_ui`. A button's label size and colour follow the game
   screen ours is shaped on (Metrics, the screen table).
4. Never all-caps on a button. The game uppercases no label anywhere: *Play game*, *Delete save
   slot*, *Back*, *Save*, *Reset*. Caps thicken a monospace block and a smaller size coarsens it;
   the two together read as a different, pixelated font.
5. The title is centred and white on its own framed strip: Settings (`Image_8` frames the header
   band `CanvasPanel_5`), Binds and Credits all frame their title band. A pick list (save slots)
   has no title at all.
6. Back is bottom-left; confirming and destructive actions are bottom-right, in every window that
   has both.
7. Collapsible sections use a small triangle at the left of an orange header, children indented
   one step.
8. Two-column rows: white label on the left, the interactive part right-aligned in a `#404040`
   cell with an orange value.
9. The scrollbar lives inside the panel frame.

## Metrics: the sizes every native screen uses `[asset]`

Read from the game's own widget assets (interfaces `ui_settings`,
`ui_keybinds`, `ui_credits`, `ui_saveSlots`; components `uicomp_settingsSlot`, `uicomp_keybindSlot`,
`uicomp_saveSlot`) and their Blueprint code. The game's
config sets no UI scale, so the engine's default DPI curve applies and sizes are in 1080p units.
Colours are the asset's linear values through the piecewise sRGB curve (0.2 `#FF7C00`, 0.25
`#FF8900`, 0.5 `#FFBC00`).

The game has four screen shapes, and every native screen of ours takes ONE of them whole:

| Shape | The game's screen | Ours |
|---|---|---|
| Pick list | save slots | the server browser |
| Settings | Settings, Binds | the Host this game window's rows, in the Prompt's frame (`ui/native_window_frame`) |
| Text window | Credits | none yet (the thanks roll is the main menu's ambient credits line, not a window) |
| Prompt | the save screen's Attention pop-up | the native dialogs (`ui/native_dialog`) and the Host this game window, both in `ui/native_window_frame` |

**Pick list** (save slots):
- window 600 wide x 700 high, centred, the `inst_uiBorder` frame over a full-size
  `inst_uiBackground` fill, black 0.5 behind; no title band;
- the list fills the top 500, inset 8 / 8 / 8 / 4, in a ScrollBox;
- a row is a 64 px card: a 64x64 square on the left (the save's thumbnail; our lock and link
  marks), then an `inst_uiButton` body under a full-row `inst_uiBorder` frame; no gap between
  cards;
- the name is 16 white on the first line; the second line carries facts in small sizes (12-16),
  each in its meaning colour (the game: the date 12 white at 0.5, the size cyan, the day number
  green, a version that differs red);
- a row has no hover; a selected row's body is tinted `#4A2205` (`#595959` otherwise), and the
  text never changes;
- the details pane is a second 600-wide column that slides out at the right on selection, with a
  header at 20, a name box (40 high, 20, `#FFBC00`) and a 150-high text box that scrolls (the
  16 px `inst_uiScroll` thumb) and wraps;
- buttons sit in a 600x200 band under the list, two columns, content-sized, labels 15 `#FF8900`
  (destructive red); actions that need a row are disabled until one is selected;
- Back: bottom-left, 64 high, label 12 `#FF8900` at top margin 27;
- the window is a fixed size: no resize grip (ours goes, with its saved size);
- what a pick list of ours has beyond the game's (the browser's Public / Custom tabs and filters,
  its status and notice lines) takes the Settings top strip's form: a row of buttons, labels 12
  `#FF8900`, above the list; status and notice text is small text, right-aligned in the button
  band's last cell;
- where ours departs from the game's look, the browser (a choice of ours, not a measurement): the
  details column is always on screen, centred with the window as one pair, and says "Pick a server
  to see its details." until a row is picked; the band's buttons fill two equal columns, 40 high
  with 8 between, with Back as the left column's last row; a card's body wears the game's
  `inst_uiButton` brush and its 64x64 square is framed `inst_uiBorder` `#BCBCBC`, a name that is
  too long is clipped at the card's edge;
- a form that creates a new thing is its own Settings-shaped window, opened by a button in the band, as the
  game's "Create new save slot" opens its own screen; the host's connection choice is a setting row in the
  Host this game window.

**Settings** (Settings 900x700; Binds 700x650):
- the frame as above, the fill inset 4 (Settings) or full (Binds);
- the title band framed, title white, 24 in Settings and 16 in Binds, top margin 7;
- a section header is the ExpandableArea: `inst_uiButtonDown` at tint 0.6, text `#FF7C00`, 24
  (Settings) or 16 (Binds); a sub-section's text `#FFAA00`, indented 25;
- a setting row is a flat 32 px strip, no gap, a 2 px divider (linear 0.2, `#7C7C7C`); its label is
  16 white and turns `#FFFF00` on hover; a value is 15 `#FFBC00` in a 64 px cell;
- controls right-aligned, 32 high: slider 256 (thumb 10x20), checkbox 32x32, combo 125x32,
  button 150x32;
- a search box is 40 high, font 16, left padding 7;
- footer buttons 64 high, the label at top margin 27, 12 (Settings) or 16 (Binds), `#FF8900`;
  Back bottom-left;
- the scrollbar 16 px, `inst_uiScroll`, tint 1.0 / 0.6 hover / 0.3 drag, inside the frame; every
  scroll box of ours uses this bar (the game's save list and Binds fall to the engine default);
- a text field in a row is the search box's form (40 high, font 16) rather than the 8-point
  terminal box; a two-way choice is a checkbox.

**Text window** (Credits): 1024x512; title band framed, title white 24 at top margin 8; a 200-wide
list column of buttons (labels 12 `#FF8900`) beside a text pane: body 14, wrapping, margin 8,
line height 1.2, in a ScrollBox with the 16 px scrollbar.

**Prompt** (the Attention pop-up): 800x500, a framed title band 60 high with the title 32 white,
a button 200x100 with its label 24 in linear (1,0.2,0), its upper half behind the window. Our native
dialogs and the Host this game window take this shape (`ui/native_window_frame`), 800 wide with the
height of their content; a check about the dialog itself (Remember for this server) is the framed bar at
the bottom, as the game's is. A title too long for one line wraps inside the window and the title band grows
with it, in every window of this shape `[?]`.
Join by IP, Join by code and the password prompt are small windows (620 wide, one label and one field, a
second pair for the password box) under the one Footer below. With Master server and relay off the Join by code window drops its boxes for one
sentence and two secondary buttons, Join by IP and Turn on (writes the Master server and relay row on; the boxes come back in the same window) `[?]`. A window that takes text uses the Settings search box
(40 high, font 16, left padding 7).

**Footer** (the one footer of our windows; the server browser's is the standard):
- a band 64 high, its buttons 44 high, 8 between neighbours;
- Back at the bottom left, at least 150 wide, label 12, `#FF8900`;
- any secondary action after Back at the same height, at least 150 wide, label 12;
- the primary action (Join, Connect, the confirm) at the bottom right, at least 200 wide, label 16; a label longer than
  its button's least width widens the button, in every language `[?]`;
- between the secondary and the primary, the status slot: it takes the rest of the row, left-aligned text centred
  vertically, wrapped inside the slot and clipped at its edge, so a status line never shares space with a button.
  It carries the action state only: why Join is off, progress, a refusal or an error (one line, two for an error;
  a hover's explanation takes it while the pointer rests on a control). Facts about a list sit under the list, not
  here: the browser's count, its age and the cut are one dim 12 px line, left-aligned across a row of their own
  (20 high) between the table and the include row, taken from the table's height so the window stays 900x700.
  A window whose status is long keeps it in the column above the footer, wrapping, and leaves the slot empty `[?]`;
- one label per button, whose colour follows the button's state: `#FF8900` enabled, the dim colour
  disabled, written by `SetFooterButtonEnabled`; a disabled button is never a second label drawn over
  the first `[?]`;
- built by `ui/native_screen_footer` (`BuildFooterBack`, `BuildFooterSecondary`, `BuildFooterStatus`,
  `BuildFooterPrimary`, in that order), used by the server browser and every window of `ui/browser_input_screens`.
  The Host this game window is built in the dialogs' frame (`ui/native_window_frame`), with its two buttons hanging below the
  frame, and uses no footer.

**Everywhere:**
- a button is the `inst_uiButton` 9-slice; its hover and press are a tint of the brush (the
  save slots: `#E7E7E7` / `#BCBCBC`; Settings: 0.8 / 0.5), never a text colour;
- no text inside a window has a shadow; the (2,2) shadow is the main menu's, over the 3D backdrop;
- the spawn menu's own strip of ours (`ui/host_tools/spawn_menu_strip`) clones the menu's tab button (`inst_uiButton`,
  label 15 in orange) and writes its labels as the menu writes "Show spoilers" (`font_ui` 16, white, inset 4) `[?]`;
- `font_ui` everywhere except where the game uses `font_terminal` (the in-row text box, 8).

A native screen that differs from its shape names the reason in a comment beside the code.

## State `[V]`

| State | Native treatment |
|---|---|
| idle | label `#FFFFFF`, row fill `#313131` |
| hover | the label turns `#FFFF00`; the fill does not change |
| selected | the row fill becomes `#4A2205`; the text does not change |
| disabled | the label greys, the fill lightens |

Hover is a text-colour change, not a background change, and selection is the reverse. So a list
row owes two independent visual channels: per-cell text colour for hover, and row fill for
selection.

This table is the Settings shape's. A pick list's card has no hover, and its selection is the
body tint `#4A2205` through the brush, the same dark amber as a selected row of the Settings shape.

### The browser follows the pick list

The browser takes the pick list shape (Metrics); it has no hover frame and no orange names of its own.

## The frame is a material, and the ladder is nesting `[V]`

The native frame's edges each carry their own pair of two-pixel bands, and the horizontal pair is
not the vertical one:

| Edge | Outer band | Inner band |
|---|---|---|
| top and bottom | `#A5A5A5` | `#585858` |
| left and right | `#919191` | `#646464` |

A raised bevel lit from above, which no flat rectangle in any thickness produces. It is the
material `inst_uiBorder`, a nine-slice box brush the game's own settings window carries as its
border image and many widget assets share.

The stepped ladders in the game's frames are nested framed boxes whose rings abut, not one box
wearing two rings. The same edge of the same native window, sampled across the list and across the
title, shows two band pairs where an inner panel sits and one where none does: one ring per box,
stacked by nesting. As built, `native_screen::AddFramedBox` clones the border image's brush onto
one border image and puts the fill underneath at full size; a box's content is inset by exactly
the ring's rendered width, `kNativeRingPx`, so a child's ring starts where its parent's ends. Both
neighbouring insets were built and measured wrong: at six the child's ring lands on the parent's
inner band and merges into a four-pixel light run the game never produces; at zero the child's ring
is painted under the parent's border and vanishes. The four is the game's own slot offset, carried
by most of its border slots and by a genuine nested pair four apart, so it scales with the layout
transform as the game's does.

Four traps, each of which cost a full cycle:

1. The game's border image is not a reflected property, so a property read returns null forever
   while its sibling resolves; walk the widget tree by outer instead (`native_screen::DonorChild`).
2. The widget-by-name lookup is not a resolvable function in this build; it was measured absent
   and deleted rather than kept as a fallback.
3. Cloning alone gave one band: the fill was added on top with an inset and painted over the
   brush's inner bands.
4. A donor with no brush art must be refused: the box picks its child order from "is there a
   donor" and classifies the children by reading the border's resource, so a donor that resolved
   with no art would be built framed and classified flat, swapping every row's fill and border.
   On the game's own back button only three of four brushes carry art.

## Decisions this page does not make

- **The coop cyan.** It is the mod's identity colour, the MULTIPLAYER menu item and the version
  line, and it appears in no native menu. Dropping it looks native; keeping it looks like us. The
  browser's own title is white, in the game's style; what is open is everything on the game's own
  main menu, which is a product call, not a measurement.
- **The expander idiom.** The server list is flat and the game's lists are collapsible trees;
  adopting the triangle for a flat list would copy the shape without the content.
- **The font.** The screens already draw with the game's `font_ui`; listed so nobody improves it.

## Three places where looking gave the wrong answer `[V]`

1. A right-panel header read as green. Sampled, its glyph body is white; there is no green in
   this palette.
2. A file size read as cyan. Sampled, plain grey.
3. The browser's own capture read as a screen whose colours work. Sampled, no runtime text colour
   on it had ever applied: the hovered row's frame was yellow while its glyphs were white, and the
   dim secondary columns and the amber version cue were all dead, because the colour call used
   was the raw setter that does not propagate to a constructed widget tree. The screen looked
   right because the part that works is the part set at build time, the column headers coloured
   before the widget is attached. A surface can be half dead invisibly, so "the capture looks
   right" is not evidence about any particular colour: sample the one you claim, against the value
   you wrote.

## Open

- The frame inset is shared by the three shell screens, and only the browser's edges have been
  sampled against the game's.
- The list's first row sits tight under the column header. Cosmetic, measured, not yet chased.

## Provenance and a measurement warning

Eleven captures of the game's menus, sampled with a dominant-colour histogram: small patches for
fills, glyph-body histograms with a background reject for text. The captures range from small to
full resolution, and the small ones cannot resolve a four-pixel band; any sub-four-pixel claim on
this page inherits that doubt and is re-sampled against the full-resolution capture before it is
relied on. Sample a repeated pattern in two places before attributing it to an object: a single
scanline is the sum of a widget stack and says nothing about which widget owns which pixel.

## Native notice modal and notification feed

Two native pieces the game already has, recorded so a coop surface reuses them and never builds a lookalike
(augment the game's own screen, principle 6). Classes are the game's Blueprints, read from their decompiled form.

### The "Attention" modal on the Start game slot screen `[V]`

- **Look.** A bordered charcoal frame (the `inst_uiBorder` material) centred over the slot list, with a black title
  bar holding "Attention" in large white monospace, centred. Under it a black scroll area with white body text and a
  thin light scrollbar thumb at the right edge. At the bottom a checkbox row: an empty dark box and the label
  "Do not show this message again" in amber (the interactive-label orange of the Text table). Below the frame, flush
  to its bottom edge, a separate grey button "Proceed" with an orange label (`#FF8900`, the standalone-button label).
- **Class.** It is NOT its own widget: it is the child canvas `canvas_saveMessage` inside `ui_saveSlots_C`
  (`ui_saveSlots_C`, checkbox `checkbox_dontShow`). Title and body are baked
  into the widget tree, not set by a function: single-purpose, no title/body/button inputs. The other native confirm,
  `ui_mess_C` (`ui_mess.cpp:68`, `upd(int action, saveSlot)`), only switches between two fixed texts ("Delete save
  slot?" / "Reset save slot?") and is not generic either.
- **Who shows it.** Visible by default; the slot screen's setup hides it when the profile holds the flag:
  `ui_saveSlots.cpp:164-173` reads `save_main.dontShopSaveDisclaimer` and collapses `canvas_saveMessage`
  (`SetVisibility(0x1)` = Collapsed) when it is true.
- **Flag.** `dontShopSaveDisclaimer` (the typo is the game's), a bool in `save_main`
  (`save_main_C`): the profile save, not the settings struct.
- **Dismiss.** The checkbox only latches a local bool (`ui_saveSlots.cpp:810-815`, bound event `:844`). Proceed
  (`:821-827`, bound event `:836`) writes the bool into `save_main`, calls `save_main->save()` and collapses the
  canvas. Proceed closes it whether the box is ticked or not.
- **For us.** A coop notice that must block until acknowledged cannot call this one. [?] Build our own from the game's
  brushes (this page's frame, title bar and orange button); never reuse `canvas_saveMessage` for other text. A
  "do not show again" flag of ours lives in our own config, never in `save_main`.

### The right-side notification feed `[V]`

- **Look.** Small rows stacked at the right edge over the menu. Each row is a round blue "i" icon on the left and one
  line of white bold pixel text, right-aligned in the stack, no frame and no fill. Rows in the capture: "Image icons
  imported", "Signals images imported", "Render finished", "Cleanup".
- **Class.** `ui_hint_C` (`umg/interfaces/ui_hint`, `ui_hint.cpp:1`): icon `Image_102`, text `Tex_infoTex`, a spring
  slide-in (`springState_X`, `Targ_X`), a `Delay(10f)` life (`ui_hint.cpp:80`) then `RemoveFromParent` (`:110`). Each
  row is its own widget in the vertical box `gamemode->hints->verT_hinTs`.
- **How to add a row.** The generic entry is the static `lib_C::addHint(FText InText, enum_notifyType type, bool
  debug, WorldContext)` (`lib.cpp:1616`). It returns at once if `settings.M_enablePopups` is off (`:1629`) or if
  `debug` is set outside the editor; else it creates `ui_hint_C`, sets `type`, adds it to `verT_hinTs` and calls
  `begin(InText)` (`ui_hint.cpp:172`). Text is the only free input: no lifetime or icon parameter; the 10 s life is
  fixed and icon and sound come from `type`.
- **Types** (`ui_hint.cpp:172-250`): `0` info (`ui/info3`, `notif_n3` sound), `1` warning, `2` error, `3` thought,
  `4` debug (`debug_alert` sound).
- **Generic.** Yes: the game's one popup path, about forty call sites (`propProcessor.cpp:587` "Cleanup", `:1012`
  "Render finished"). The mod already watches and replays it (`kOpHint`, `protocol.h:2429`). A short coop event line
  calls `addHint`; it does not build a row.
- **HINTFEED.** This feed is the candidate base for the HINTFEED board row (player event popups).

## The chat's lines

What players write is `#ECECEC`; the nick keeps its own colour. A line of the mod's has the colour of what it is about
(`kKindColours`, `coop/notice/hint_queue.h`). The shades are ours, soft and light over the game's dark ground; no pure red
and no pure yellow.

| Colour | Hex | What it is about |
|---|---|---|
| Orange | `#EDA263` | something the player did was refused |
| Green | `#93D18C` | something the player did is confirmed |
| Light blue | `#8FBFE8` | what the player has to know: a notice, a changed rule |
| Yellow | `#E6D27A` | who connects, joins and leaves |
| Purple | `#C09AE6` | a cheat somebody used |
| Grey | `#A8ADB5` | what else others do: a skin, an email, a signal, the host sleeping or saving |

## World HUD (nameplates)

The floating plate over another player is drawn by the viewer's own style (a preset, or the Custom rows). Every colour
below is the whole list: a plate uses none that is not here. The game has no bars and no icon for health, so the plate
borrows the HUD's own pieces: its terminal face, its stat icons and its text shadow.

| Colour | Hex | Where it is used |
|---|---|---|
| White | `#FFFFFF` | the name when the style says white; the health text while health is 60 or more (ramp) |
| Own name colour | the player's pick | the name when the style says own |
| Hurt flash | `#FF3030` | the name, the ping and the health while the player is flashing from a hit |
| Occluded grey | `#9E9EA4` | the name, the ping and the health while geometry hides the head; the ping's own colour |
| Ramp orange | `#E8A04A` | health from 30 up to 59 (ramp) |
| Ramp red | `#D23C32` | health below 30 (ramp and the classic ramp) |
| Fixed red | `#D23C32` | health in the "Red" colours, at every health (the ramp's red). The HUD's own health tint, `#95001C`, was too dark to read over the world |
| Classic green | `#3CB043` | health from 60 (classic bar only) |
| Classic yellow | `#E8C547` | health from 30 up to 59 (classic bar only) |
| Hunger | `#874E2A` | the hunger icon and number: the HUD's food tint |
| Sleep | `#4969A9` | the sleep icon and number: the HUD's stamina tint |
| Box | black at 25% | the optional box behind the plate: the game's own floating label box |
| Bar frame | black | the 1 px frame of the classic bar; its back is a third of the fill colour |

- **Classic green is that preset's exception.** The green ramp (green, yellow, red) exists only in the Classic bar
  preset and in a Custom plate that picks the green and red colours; every other style uses the white and orange ramp or
  the fixed red. `[?]` the three greens and yellows are ours, not measured from the game.
- **Fonts.** The name and the health text use the game's menu font (`font_ui`) or the terminal font (`font_terminal`,
  FSEX300) as the style says, at 16 Slate units times 1.25 (`kPlayerPlateScale`) times the nameplate size row
  (`ui.plate.size`) `[?]`; the hunger and sleep numbers always use the terminal face with the HUD's (1.5, 1.5) black
  shadow. The name keeps a 1 px black outline.
- **Icons.** Hunger and sleep draw `icon_hunger` and `icon_stamina` at 12 units, tinted as above; they are HUD
  assets, loaded by path where the HUD is not resident (the main menu, for the settings preview). The voice icon is ours
  (`ui/voice_icons`), 22 units: a green microphone while the player is heard near, an amber walkie-talkie on the radio, and
  a struck-through white microphone when they are muted or have voice off. The voice lines draw the same three.
- **Box.** The optional backdrop pads the plate's lines 6 units across and 2 down, in black at 25%; the chat bubble stands
  outside it.
- **Place and size.** The plate stands on a whole window pixel (and a quarter past it), kept until the head is 0.6 px from it,
  and its distance scale moves in steps of 1/24, held until the asked scale is 0.6 of a step away. Slate rounds each vertex by
  itself, so a plate at a fraction of a pixel would let the name, the away mark and the numbers twitch against each other `[?]`.
  It stands 33 cm over the head of the game's own body, and higher by what a worn skin takes over its head more than that body
  does, up to 90 cm; the sound of the voice stays at the 33 cm point `[?]`.
- **Health position.** The health element has its own line over the name (`above`), under it (`below`, every preset), or
  under the hunger and sleep row (`under_stats`, which is `below` with both off). `stats` puts it first in that row, as a
  heart and the number drawn like its neighbours, in the health colour; only a number (or a number when hurt) can stand there,
  and sticks and the bar, too wide for the row, stay under the name. A collapsed health (hurt at full health) takes its gap
  with it, so the rest of the row stays centred. The chat bubble stays the topmost thing while it fits over the lines.
- **The bubble holds itself.** A chat bubble never moves the plate: the screen's edges hold the plate by its lines alone, and the
  bubble is painted sideways by its own overhang, or under the lines when it does not fit over them `[?]`.
- **The heart is ours.** The game has no heart picture that takes a tint (its one is a shaded chat emoji), so the plate draws a
  12 by 12 white mask on the grid of `icon_hunger` and `icon_stamina`, built from rows of text in the code and tinted with the
  health colour, so it follows the colour option and the hurt flash with the number.
