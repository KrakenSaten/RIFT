# RIFT 2 — architecture

What was built, where the lines are, what it costs, and what it changed outside
itself. The reasoning for the classic build is in the root
[`ARCHITECTURE.md`](../../ARCHITECTURE.md) and still holds for everything below
the presentation layer.

---

## 1. The shape

```
                      MeshCore  (untouched)
                          │
        MyMesh.cpp  ──  ui-rift/Rift*.h          the mesh, and RIFT's services:
                          │                      message log, unread, drafts, scopes,
                          │                      mutes, air log, repeater session, radar
   ───────────────────────┼─────────────────────────────────────────────────────────
                      R2Model.h                  the seam: plain data, free functions
                     ╱          ╲
     R2ModelDevice.cpp          tools/rift2/sim/SimModel.cpp
     UITask.cpp                 (a made-up mesh on a desk)
     (the device)
   ───────────────────────┼─────────────────────────────────────────────────────────
        R2Core.h  R2Shell.cpp                    shell: chrome, navigation, sheets, menu
        R2Home  R2Thread  R2Mesh  R2Scan         screens
        R2System  R2Repeater  R2Logs
        R2App.cpp                                settings, conversation model, glue
        R2Gfx.h  R2Text.h  R2Flush.h             renderer, text, row diff
        R2FontData.{h,cpp}                       generated
```

`examples/companion_radio/ui-rift2/` is the whole of it: about 7,100 lines, against
the classic `UITask.cpp`'s 9,481.

### The seam

No screen includes `MyMesh.h`, `target.h` or an Arduino header. They include
`R2Model.h` - structs and free functions - which has two implementations chosen at
link time. On the device it is a thin reading of the mesh and the board; on a desk
it is `SimModel.cpp`. There is no interface class and no virtual call, and nothing
in the firmware exists for the simulator's sake.

That line is also the brief's line. Above it is presentation, and all of it is
new. Below it is MeshCore and RIFT's services, and none of it was rewritten: the
services that are already host-clean (`RiftMsgLog`, `RiftRxLog`, `RiftEventLog`,
`RiftRepeater`, `RiftScopes`, `RiftMutes`, `RiftClock`, and the pure logic in
`RiftLogic.h`) are used directly through their own headers, with their tests.

`R2ModelDevice.cpp` and `UITask.cpp` are the only two files that touch MeshCore or
hardware. `static_assert`s at the top of the first pin every constant the screens
mirror (`MAX_TEXT_LEN`, `MAX_PATH_SIZE`, the advert types, the send results, the
LPP type codes), so upstream renumbering one fails the build rather than changing
behaviour.

### Views, sheets, the shell

A `View` is a destination: `render`, `key`, `tap`, `drag`, `legend`, `commands`.
A `Sheet` is a view drawn over one that owns input until it closes. The `Shell`
holds four root views (the spaces), a stack of pushed ones, and up to three
sheets; it draws the status strip and the legend, routes input, and gives a key
its default meaning when a view declines it - which is how BACKSPACE is "back",
the roll is "next space" and SPACE is the menu on every screen without any screen
implementing them.

`onEnter`/`onLeave` fire on navigation and never for a sheet. In the classic build
that rule was a tested function consulted at each call site; here a sheet is not
the current view, so there is no call site to get wrong.

Nothing allocates after start-up. Every view and sheet is one instance for the
life of the device.

---

## 2. Rendering

### Why not `DisplayDriver`

It is a 1-bit cell font with integer scaling, a fill and an outline. The classic
UI spent real effort on what it lacks: masks painted over a history because
nothing could clip it, a wordmark that could not be sheared, `ø` synthesised from
an `o` and a line, a translation table for the fourteen accented letters CP437
happens to have.

`R2Gfx.h` draws into the same 320x240 RGB565 canvas `ST7789NativeDisplay` already
owns - it asks for the buffer with one new accessor - so nothing about the panel
changed. What it adds:

- **4-bit anti-aliased glyphs**, blended over whatever is underneath.
- **Proportional metrics**, so text can be measured, fitted with an ellipsis, and
  wrapped by width.
- **A clip rectangle**, honoured by every primitive. A scrolled history is clipped
  to its band; a sheet's content cannot leave its frame.
- **The leaning edge** (`slab`), anti-aliased, which is the visual language's one
  ornament.
- **A red filter**, so the red theme is one function for every colour that is not
  a role.

It is about 350 lines, header-only, with no allocation and no virtual call.

### Fonts

`tools/rift2/fontgen.py` rasterises Inter at five sizes and writes
`R2FontData.{h,cpp}`. The output is committed; the firmware build needs neither
Python nor the font. 69 KB of tables. See [`FONT-LICENSE.md`](FONT-LICENSE.md).

The tables are declared `extern` in the header and defined once. The first build
had them `static const` in the header, which is a copy per including file: 300 KB
of flash before it was noticed in the size report.

### Sending only what changed

The screens are immediate-mode: each frame is drawn whole. That is what keeps them
simple, and it is what the classic build did.

What the classic build then did was send all 240 rows - 40.7 ms measured, with the
SPI bus the SX1262 shares held for all of it - about once a second, whether or not
a pixel had moved. Its own notes name the order of fixes: suppress the unchanged
redraw first, then shorten the transfer.

`R2Flush.h` does both, without the screens knowing. Each row of the finished frame
is hashed and compared with the hash of what the panel last received. Rows that
differ are sent in as few runs as is sensible (runs fewer than six clean rows
apart are joined, since each run costs an address window); a frame that matches
is not sent at all. Hashing reads the frame once, from PSRAM, and touches no bus
the radio is on. A second frame buffer to compare against would have cost 150 KB
and twice the reading.

| | Classic | RIFT 2 |
|---|---|---|
| An idle second | 240 rows, ~40.7 ms of bus | 0 rows unless the clock minute turned |
| One keystroke in a conversation | 240 rows | ~15 rows (32 for the first, as the legend changes) |
| Opening a screen | 240 rows | up to 240 rows |

The right-hand column is counted in the simulator; the milliseconds they become
on the device are not yet measured, and Diagnostics has the three rows that will
say - *Rows sent*, *Bus held per frame*, *Draw and compare*.

A 32-bit hash can collide, leaving one row stale until it next changes: for 240
rows that is about one frame in eighteen million, and every wake from sleep forces
a full send regardless, because `turnOn()` re-initialises the panel.

---

## 3. Memory

| | Classic 0.9.5 | RIFT 2 |
|---|---|---|
| Static RAM | 219,916 B (67.1%) | 219,116 B (66.9%) |
| Flash | 1,707,297 B (26.1%) | 1,817,441 B (27.7%) |

Flash grew by about 110 KB: 69 KB of font tables and the rest code.

Static RAM is level, and that took a decision. Internal RAM is what the Wi-Fi and
Bluetooth stacks need when SCAN starts, so the UI's own state - every view, every
list buffer, every sheet - is allocated once at start-up from PSRAM
(`bigAlloc()`), where a list of eighty conversations costs nothing that matters.

The message log is the exception and stays in internal RAM, as it was. It is
written to flash straight from its own memory, and a flash write whose source is
in PSRAM is bounced through a 32-byte buffer by the IDF: several hundred flash
operations for one save, on a loop with no watchdog.

---

## 4. What changed outside `ui-rift2`

Five files, all additive.

| File | Change |
|---|---|
| `src/helpers/ui/ST7789NativeDisplay.{h,cpp}` | `canvasBuffer()` and `flushRows(y0, y1)`. Nothing existing was altered; the classic UI does not call them |
| `examples/companion_radio/ui-rift/RiftRadar.h` | The proximity alert is raised through a function pointer instead of a `UITask*`. It included `UITask.h` to call one method, which tied the radios to one UI - and there are now two with a class of that name |
| `examples/companion_radio/ui-rift/UITask.cpp` | Three lines: attach to the radar through that pointer |
| `variants/lilygo_tdeck/platformio.ini` | The shared flags moved to a `[rift_tdeck]` section; `LilyGo_TDeck_rift` builds `ui-rift2`, `LilyGo_TDeck_rift_classic` builds `ui-rift` |
| `.github/workflows/rift-build-check.yml` | The classic environment joins the build matrix; the simulator's self-test joins the tests |

`MyMesh.cpp`, `main.cpp`, `AbstractUITask.h`, the drivers, and everything under
`src/` other than those two accessors are untouched. The companion protocol, the
screen-dump command and `tools/rift-screenshot.py` work as before; the dump's
screen numbers map to the nearest RIFT 2 screen.

### Persistent data

`/rift_msgs.dat` is `RiftMsgLog`'s, unchanged.

`/rift.cfg` keeps the classic layout - flags, radar watches, channel scopes,
timezone, mutes, favourites, each "a count, then that many records", read until
the file runs out. RIFT 2 appends one tagged section of its own (`'R' '2'`, a
length, the theme, three flags). So:

- a device upgraded from 0.9.x keeps everything, and sees the first-run card once;
- a device flashed back to the classic build keeps everything the classic build
  knows, and its next save drops RIFT 2's section;
- the classic *message popup* flag is preserved across RIFT 2's saves, though
  RIFT 2 does not use it - banners have their own.

The codec works on a buffer (`configEncode`/`configDecode`), so it is tested
without a filesystem, including a file cut short at every possible length.

---

## 5. Testing

Three layers, and what each can and cannot say.

**Unit tests** - `test/test_rift2_logic`, 26 tests, in the `native` environment
with the existing suites. Text translation (including that no input can produce a
byte the body font cannot draw), line breaking, the menu's matcher, the row diff,
the line editor, the list cursor.

**The simulator's self-test** - `tools/rift2/sim/build.sh --selftest`, 123 checks.
The real screens, driven by scripted keys, with state checked afterwards: that a
line was sent and its draft cleared; that SPACE is the menu on an empty line and a
character on a full one; that deleting to empty does not leave; that the roll
edits while a line holds text; that a message under a sheet stays unread; that
the safe button is the default on every sheet that can lose something; that SCAN
does not start the radios until asked; that the settings file round-trips and
survives truncation. Most of these were regressions at least once in the classic
UI, where they could only be caught on hardware.

**The renders** - `tools/rift2/sim/build.sh`, 60 scenes to PNG. Every screen in
every state that has a different layout, in the themes where the difference
matters. This is how the design was iterated: three passes, each ending in a
contact sheet (`sheet.py`) read as pixels. It found, among others, a time column
too narrow for its text, a hop count that read as hours, a sheet clipping its own
content, and a menu label running under its hint.

**The palette** - `tools/rift2/palette.py --check` reads the theme tables out of
the source and fails on any pairing under its floor. It is why the red theme is a
table of its own.

**Firmware builds** - `LilyGo_TDeck_rift`, `_rift_classic`, and the four stock
T-Deck environments all build. RIFT 2's own sources compile with `-Wall -Wextra`
and no warnings.

What none of this covers is in the [README](README.md#what-has-not-been-verified).

---

## 6. Limitations and what is next

- **Not yet run on hardware.** First, and above everything else here.
- **Unread is still session-only**, and a muted channel still counts unread - both
  as before.
- **Latin-1 only.** Cyrillic, Greek and CJK draw as the hollow square. The font
  pipeline takes a code-point table; the display encoding is one byte, so going
  further is a wider glyph index rather than a new renderer.
- **Emoji are text** (`:)`, `+1`, a heart), through the classic table.
- **The air log shows no per-packet detail view**; a message's text wraps in
  place, which was the classic behaviour.
- **SCAN's source switch and a repeater's four keys are letters.** Both are in the
  legend and both are also reachable by tap; they are the two places a letter is a
  command, because neither screen has anything to type into.
- **Radio parameters are read-only on the device**, as before: frequency,
  spreading factor and power are set over the companion protocol.
- **`ui-rift` is still in the tree.** Once RIFT 2 has been lived with, the classic
  `UITask.cpp` can go; the service headers beside it stay, and could then move
  somewhere whose name does not suggest a UI.
