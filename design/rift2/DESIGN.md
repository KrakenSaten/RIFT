# RIFT 2 — the design

How it is driven, how it looks, and why. The implementation is
`examples/companion_radio/ui-rift2`; every coordinate and colour below is read
from it.

---

## 1. Interaction

### One grammar

| Input | Meaning |
|---|---|
| Roll up / down | Move through what is in front of you |
| Roll left / right | The sibling of where you are: the next space at the top level, the next conversation inside one. The caret, while a line holds text |
| Click, or ENTER | Act on the focused thing. Send, when a line holds text |
| BACKSPACE | Delete. With nothing to delete, one level back |
| SPACE, on an empty line | The menu |
| Any other key | Goes where text goes: the line being written, or the list's filter |
| Double click | HOME |
| Long press | The menu, without the keyboard |
| Tap | A row: select, and on the second tap act. A legend entry: that key. The strip: that space, or back |
| Drag | Scroll |

That is the whole of it, and it does not change from screen to screen. Four
decisions sit behind it.

**SPACE is the menu when it cannot be a character.** A message never begins with a
space and neither does a search, so the largest key on the board is free exactly
when a menu is wanted, and is an ordinary space the moment there is text before
it. No key had to be taken away from typing, which is what every other choice
cost: this keyboard has no Esc, no function row, and `SYM` is a working symbol
layer.

**BACKSPACE is back when there is nothing to delete.** The classic UI found this
and it is kept. It has one consequence worth knowing: deleting a line to empty
does not leave; the press after that does.

**The roll is never ambiguous.** Left and right mean "sibling" - and while a line
holds text, the sibling is the neighbouring character. The classic build had no
caret and the roll always changed screen, so a slightly sideways flick while
scrolling a conversation left it with a half-typed line. Here a line with text in
it holds the roll.

**Letters belong to text.** On a list they filter it, with no mode to enter:
HOME, MESH and SYSTEM all narrow as you type, and the same typing in the menu
narrows everything. The two screens that take letters as keys are the ones with
nothing to search - a repeater's `L S T C`, and SCAN's `S` - and both name those
keys in the legend.

### The legend

The bottom 16 pixels name the keys that do something *now*: `↵ Send  ⌫ Delete  ↔
Caret` while a line holds text, `↵ Open  ␣ Menu  A-Z Find` on a list. It replaces
every "ENTER: open  BACKSPACE: back" sentence the classic screens carried, it is
always in the same place, and each entry is a touch target that presses its key.
It can be hidden (SYSTEM → Key legend) once it has been learned; SPACE still opens
the menu.

### The menu

`SPACE`, from anywhere. With nothing typed: what this screen can do with the thing
under the cursor, in bold, then where else you can go. Typed into: every action,
every setting and every conversation on the device, best match first.

It is the answer to discoverability on a device with no room for buttons. A new
capability goes in one list and is findable from everywhere; nothing needs a key
of its own. It is also the fastest route to anything: `SPACE` `b j` `ENTER` is a
conversation with Bjørn from the SCAN screen.

### Spaces

Four, left to right: **HOME**, **MESH**, **SCAN**, **SYSTEM**. A conversation, a
repeater, a log are one level under a space, and BACKSPACE comes back from them.

The classic build had five tabs. What changed:

- **RIFT + COMMS → HOME.** "Is the mesh alive" and "did anyone say anything" were
  two screens; they are the two things anyone picks the device up to learn, and
  both fit on one. The three buttons the old home carried (discover, advert near,
  advert mesh) are menu commands, reachable from everywhere instead of from one
  screen.
- **NODES → MESH**, with the node card folded into a pane beside the list.
- **RADAR → SCAN**, with its three views folded into one.
- **SYSTEM** keeps its name. The air log is reached from HOME's pulse - it is the
  detail behind that summary - as well as from SYSTEM and the menu.

### Sheets

A sheet is drawn over a screen and owns the keys until it closes: a menu of
actions, a field, a confirmation, a piece of information that must be
acknowledged. The screen underneath is never told it was left, which is the rule
the classic build wrote down after two shipped bugs (a popup that tore the
Bluetooth controller down mid-scan; one that wiped a key while it was being read).
Here it is structural - a sheet is never the current view.

A message arriving is **not** a sheet. It takes the status strip for four seconds
- who, and the start of what they said - and takes nothing else: not the keyboard,
not the part of the screen being read. The classic popup needed a per-screen
"is this modal" question to avoid stealing a half-typed line; a banner cannot
steal anything, so the question is gone.

### Losing something

One form, everywhere it applies - removing a channel, a factory reset, a
destructive command sent to a repeater: the words **CANNOT BE UNDONE**, what
exactly is lost in numbers, two buttons with the safe one under the cursor, and
`RIGHT` then `ENTER` to do it. A tap chooses a button; only ENTER fires one.

The four texts the classic build kept because they prevent a loss rather than
explain a thing are all still here: *Write it down - it is not shown again*; *Open
topic: anyone with the name can read it*; why Public cannot be removed; and that
removing a channel erases its key and its messages.

---

## 2. The visual language

Called **Faultline**, after the one piece of ornament in it.

### The cut

A rift is a fault line, and the mark is the word cut along a shallow diagonal with
the two halves slipped past each other and the signal colour lying in the gap.
The classic wordmark wanted that shear and could not have it - its driver had no
clipping, so the halves could not be drawn separately.

The same slope is the system's only decoration: a block whose edge leans one pixel
for every two rows. It is the leading edge of the active tab, the end of the
focused row, the title of a sheet, an unread count, the prompt. It was chosen
because it is exactly the slope a 16-level edge draws with no stepping - alternate
rows put half a pixel on the boundary - so it is crisp where a curve would not be.
Nothing is rounded.

### Type

**Inter**, rasterised to 4-bit coverage at five sizes by `tools/rift2/fontgen.py`
and drawn straight into the frame buffer.

| Role | Size | Weight | Used for |
|---|---|---|---|
| `SM` | 10 px | medium | Labels, meta, the strip, the legend |
| `MD` | 12 px | medium | Body |
| `BD` | 12 px | bold | Names, emphasis, unread |
| `LG` | 16 px | bold | The Nordic picker |
| `XL` | 30 px | bold | The one large reading on a screen; the wordmark |

The classic text was a 6x8 cell at a 12 px pitch: capitals 7 px tall, about
1.2 mm on this panel. Body text here has 9 px capitals at a 15 px pitch and holds
slightly more characters to the line, because it is proportional. A full-screen
list is 12 rows where it was 17; a conversation shows about twice as many messages
as before, because one no longer costs a name row.

Only the regular weight of Inter is assumed to be installed, so the medium and the
bold are synthesised: each glyph is drawn at eight times its size with a
fractional-pixel stroke and box-filtered down. The body is deliberately a little
heavier than regular - thin strokes are the first thing sunlight takes.

Digits are tabular, so a column of numbers does not shimmer as it updates.

Text is held as one byte a glyph: ASCII, Windows-1252, Latin-1, and a control
range of symbols. That makes the whole of Western European text drawable - the
classic translator knew fourteen accented letters - while keeping wrapping a
matter of counting bytes. What still cannot be drawn is a hollow square, once per
run, on the classic project's own reasoning: a block that admits it cannot draw
the thing beats a shape that looks as if it means something.

### Colour

Roles, not colours; three tables. Every pairing below is computed after RGB565
quantisation by `tools/rift2/palette.py`, which reads the values out of the
firmware source and fails if any is under its floor.

| Role | Night | Day | Red |
|---|---|---|---|
| `bg` | `#000000` | `#FFFFFF` | `#000000` |
| `ink` | `#FFFFFF` 21.0 | `#000000` 21.0 | `#FF0000` 5.25 |
| `ink2` | `#B5BABD` 10.7 | `#394142` 10.5 | `#DE0000` 4.11 |
| `ink3` | `#8C8E8C` 6.4 | `#5A6163` 6.3 | `#BD0000` 3.16 |
| `accent` (a fill) | `#FFB200` | `#FFB200` | `#FF0000` |
| ink on `accent` | `#000000` 11.6 | `#000000` 11.6 | `#000000` 5.25 |
| `hi` (emphasised text) | `#FFB200` 11.6 | `#000000` 21.0 | `#FF0000` 5.25 |
| focused row | amber / black 11.6 | black / white 21.0 | red / black 5.25 |
| `ok` | `#39CB00` 9.7 | `#296500` 7.1 | `#DE0000` 4.11 |
| `warn` | `#FF5931` 6.7 | `#C62810` 5.7 | `#FF0000` 5.25 |

**The accent is Signal Amber.** Against black it is 11.6:1, nearly twice the
classic orange, and black on it is the same - the pairing hazard signs use,
because it is the most legible two-colour pair there is. Against white it is
1.8:1 and may not stand alone, so by day the amber only ever appears as a fill
with black on it, the focused row becomes black with white text, and "emphasised
text" is ink. The same roles, the highest contrast each field allows.

**Red is its own table, not a filter.** Its first version was the night table
through a luminance filter, and the checker found it drawing a blue name at
1.13:1. Pure red against black is 5.25:1 and nothing in one channel can exceed
it, so the theme is held to 2.5:1 rather than 4.5:1 - it is for dark-adapted eyes
with the panel the only light in view, where the complaint is too much light. Hue
is gone there by design; emphasis and warning fall back on being bold, a block or
a word, which they already are.

**Identity colours** - twelve, of which the first four are the channels' - are
the classic project's, unchanged: all of them sit in the one band of lightness
that is 4.5:1 against both black and white, so an identity does not change
between themes. In RIFT 2 a channel's colour is on its `#` and a person's on their name.

**Nothing means something by being greyer.** State is a shape: filled or hollow
for fresh or stale, present or absent, near or far; a bar down the edge for your
own messages; a block for LIVE and an outline for IDLE. `ink2` and `ink3` are for
things that are secondary, never for things that are different.

### The grid

```
y   0 ┌──────────────────────────────────────────┐
      │ status strip                         18  │  tabs or back+title · unread · GPS · clock · battery
   18 ├──────────────────────────────────────────┤
      │                                          │
      │ body                                206  │  16 px rows, 15 px text lines, 6 px margins
      │                                          │
  224 ├──────────────────────────────────────────┤
      │ legend                               16  │  the keys that do something now
  240 └──────────────────────────────────────────┘
```

A pane split is at x = 180 (MESH) or 204 (SCAN), with a hairline. The thumb that
shows a list is longer than its window is 3 px at the right edge of whatever it
belongs to.

### Parts

- **Focused row** - the selection fill, ending in the cut. The only fill on a
  screen that means "this one".
- **Chip** - a label in a filled block with a leaning edge: a state (LIVE), a
  count, a sheet's title.
- **Section** - small capitals on a hairline.
- **Pair** - label left, value right, on one row. A setting and a reading share
  this, so a setting's value stands where a reading would.
- **Empty state** - what is empty, in bold, and what to do about it, under it.
  "No nodes heard since boot" is a different statement from "no nodes heard".
- **Keycap** - an outline around a key's glyph, in the legend. An outline, so it
  reads as a key and never as a selection.

---

## 3. Screen by screen

**HOME** - *is the mesh alive, and who is talking.* The pulse: state as a block
(filled while heard, hollow once idle), last packet's age and signal, twenty
minutes of traffic a column a minute stacked by kind, with its key. Under it,
conversations: channels in slot order - a list whose positions can be learned
is worth more than one ranked by traffic - then direct conversations by their
newest message. Each row: kind and identity colour, name (bold if unread), the
newest line, marks for draft and mute, unread count, age. Typing filters, and a
filter reaches every contact that can take a message: that is how a first message
starts. Roll above the first row to the pulse; ENTER there is the air log.

**A conversation** - time, name, text, on one line, wrapping under the text. At
the right of the first line, what happened to the packet: hops for something
received; `sending…`, a check and the round-trip time, or `no ack` for something
sent. Your own messages carry a bar down the left edge rather than sitting on the
right, which would cost half the width of every line. The line being written
grows to three rows and shows how close it is to what MeshCore will carry.

**MESH** - *who is out there, how far, by what road.* A fixed column per hop
count, 0 to 10+ and `?`; the count is a number and the bar under it a length. The
list: fresh or stale as a filled or hollow mark, pinned nodes first, hops in a box
(a bare "3h" beside an age of "40m" read as three hours forty), age. The pane:
what the node is, when it was heard, whether anything has ever come back from it,
and its advert's route as a chain from this device down to it - the network
visualisation that is true on a panel this size. `*` pins. ENTER offers only what
would work.

**SCAN** - *what Wi-Fi and Bluetooth is around me.* The count, large; three bands
by signal as countable cells; devices strongest first with watched ones pinned
above whether or not they are in range; and the band over time. It does not listen
until ENTER, and says that it sends nothing.

**SYSTEM** - one list, sections on hairlines, each setting with its value. Factory
reset is alone under its own heading at the end.

**A repeater** - status as pairs, telemetry, and the answers to commands as
scrollback. `L` `S` `T` `C`; the legend offers only what this kind of node
answers.

---

## 4. What was decided against

- **A topology graph.** A 320x240 panel cannot place forty nodes faithfully; the
  classic project built one, measured why it failed, and its reasons hold. One
  route as a chain is the honest version.
- **Bubbles, avatars, a tab bar at the bottom.** They are a phone's answers to a
  phone's constraints. This has a keyboard and 240 rows.
- **Icons instead of words.** There are twenty-two small icons, and every one sits
  beside the word or the name it qualifies.
- **A brightness setting.** The classic notes say this panel's backlight has no
  level to read; nothing here assumes otherwise. The red theme is the answer to
  "too bright at night".
- **Unread that survives a reboot.** Still session-only, as before. It wants a
  read position per conversation in the message log's file, which is a change to a
  persistent format and was out of scope for a presentation rewrite.
