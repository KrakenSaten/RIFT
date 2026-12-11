# RIFT 2

A redesign of RIFT's on-device experience for the LilyGO T-Deck: a new renderer, a
new navigation model, new screens, and a new visual identity, over the same
MeshCore stack and the same RIFT services.

Every picture here is the firmware's own frame buffer. The screens are compiled
unchanged for a desk and run against a made-up mesh (`tools/rift2/sim`); what is
written out is byte for byte what the panel would have been sent. None of it has
been seen on hardware yet - see [what has not been verified](#what-has-not-been-verified).

| | |
|---|---|
| [`DESIGN.md`](DESIGN.md) | The interaction grammar and the visual language, with the reasoning |
| [`ARCHITECTURE.md`](ARCHITECTURE.md) | How it is built, what it cost, what it changed outside itself, how it is tested |
| [`FONT-LICENSE.md`](FONT-LICENSE.md) | Inter, and the terms it is embedded under |

<p>
<img src="screens/home.png" width="320" alt="HOME: mesh state and twenty minutes of traffic above the conversation list">
<img src="screens/thread-public.png" width="320" alt="A channel conversation, set like a terminal">
</p>
<p>
<img src="screens/mesh.png" width="320" alt="MESH: hop histogram, node list, and the selected node's route as a chain">
<img src="screens/menu.png" width="320" alt="The menu: this screen's actions, then everything else, filtered by typing">
</p>

---

## What it is trying to be

A radio you drive from its own keys, that answers the question you picked it up
for before you press one.

The classic RIFT was five tabs, each asking you to choose what to look at. It was
careful work - most of its rules are kept here, and its measurements are why this
could be built at all - but it had been grown one screen at a time against a
display driver made for a 128x64 OLED. Three things followed from that driver and
shaped everything: text was a 6x8 cell with fourteen accented letters in it,
nothing could clip, and every frame went to the panel whole.

RIFT 2 starts from the hardware instead.

**The panel is landscape, so screens are panes.** A list on the left and the thing
under the cursor on the right: MESH shows the selected node's route beside the
list, SCAN shows the 2.4 GHz band beside the devices. Three of the classic build's
view toggles disappear, because what they toggled between now fits at once.

**The keyboard is the point, so everything is a keystroke.** SPACE on an empty
line opens a menu of what this screen can do and then of everything else on the
device, filtered as you type. There are no hidden letter keys to learn and nothing
that can only be found by walking to it: `SPACE adv ENTER` sends an advert from
anywhere.

**The trackball is one hand, so one grammar covers it.** Roll to move, click to
act, double click for home, hold for the menu. The row along the bottom names the
keys that do something right now, and each is also a place to tap.

**The radio shares its bus with the screen, so the screen stays off it.** Only the
rows that changed are sent. A keystroke is a sliver of the frame; a second in
which nothing moved sends nothing.

## What is new

- **HOME is the inbox and the signal dashboard at once.** Mesh state, last packet,
  twenty minutes of traffic by kind, and under it every conversation with its
  newest line and unread count.
- **Conversations set like a terminal.** Time, who, and the text on one line;
  about twice as many messages on the panel. A cursor walks back through them, and
  ENTER on one offers a reply to its sender, a direct message to them, or its
  details.
- **A caret.** The roll moves it while a line holds text, so a typo forty
  characters back is no longer forty backspaces - and a stray roll mid-sentence no
  longer leaves the conversation.
- **The menu** (SPACE, long press, or a tap on the strip): context actions first,
  then every action, setting and conversation, by typing.
- **MESH as one panel**: a fixed column per hop count, the node list, and the
  selected node's route drawn as a chain of repeaters, with `?` where a hash is
  ambiguous.
- **SCAN as one panel**, and it no longer starts the Wi-Fi and Bluetooth radios
  because the cursor rolled past it.
- **Anti-aliased proportional type**, the whole of Latin-1 instead of fourteen
  letters, and three themes: night, day, and a red one that keeps dark-adapted
  eyes.
- **Banners instead of popups.** A message arriving elsewhere takes the status
  strip for four seconds and never takes the keyboard.
- **First run**: name, time zone, theme, and the five lines it takes to learn the
  keys.
- **Boot is 2.5 s shorter**: the splash was a timer, and the boot screen is
  already on the panel while the mesh starts.

## What was kept, deliberately

Everything below the presentation layer. MeshCore is untouched. The RIFT services
- message log, unread, drafts, favourites, scopes, mutes, the air log, the tropo
detector, the clock consensus, the repeater session, the radar - are the same
files, used through the same interfaces. `/rift.cfg` and `/rift_msgs.dat` are read
and written in the layout the classic build wrote them, so a device upgraded to
RIFT 2 keeps its channels, history, watches and settings, and one flashed back
loses only RIFT 2's own three settings.

And the rules the classic build paid for: compute contrast rather than judge it;
state is a shape, never a grey step; an unknown hop count is `?` and never a
guess; an empty list says why it is empty; the safe button is the one under the
cursor; a selection is an identity, not a row number.

The classic UI is still in the tree and still builds, as
`LilyGo_TDeck_rift_classic`.

## Every screen

| | | |
|---|---|---|
| <img src="screens/boot.png" width="210"><br>Boot | <img src="screens/onboard-1.png" width="210"><br>First run | <img src="screens/onboard-4.png" width="210"><br>First run: theme |
| <img src="screens/home.png" width="210"><br>HOME | <img src="screens/home-day.png" width="210"><br>HOME, day | <img src="screens/home-red.png" width="210"><br>HOME, red |
| <img src="screens/home-find.png" width="210"><br>Typing filters | <img src="screens/home-banner.png" width="210"><br>A message arriving | <img src="screens/home-pulse.png" width="210"><br>The pulse, focused |
| <img src="screens/menu.png" width="210"><br>The menu | <img src="screens/menu-typed.png" width="210"><br>...typed into | <img src="screens/keys.png" width="210"><br>Keys |
| <img src="screens/thread-public.png" width="210"><br>A channel | <img src="screens/thread-dm.png" width="210"><br>A direct conversation | <img src="screens/thread-public-day.png" width="210"><br>Day |
| <img src="screens/thread-compose-long.png" width="210"><br>A long line, caret mid-text | <img src="screens/thread-cursor.png" width="210"><br>The message cursor | <img src="screens/thread-actions.png" width="210"><br>...and ENTER on it |
| <img src="screens/thread-nordic.png" width="210"><br>Two taps of a vowel | <img src="screens/room-login.png" width="210"><br>A room asks for its login first | <img src="screens/nolegend.png" width="210"><br>Legend hidden |
| <img src="screens/mesh.png" width="210"><br>MESH | <img src="screens/mesh-deep.png" width="210"><br>A long route, one hop ambiguous | <img src="screens/mesh-day.png" width="210"><br>Heard by flood: no route |
| <img src="screens/mesh-node.png" width="210"><br>What a node can be asked | <img src="screens/mesh-details.png" width="210"><br>Details | <img src="screens/discover.png" width="210"><br>Repeaters in range, both directions |
| <img src="screens/repeater.png" width="210"><br>A repeater | <img src="screens/repeater-cmd.png" width="210"><br>Commands | <img src="screens/repeater-confirm.png" width="210"><br>...confirmed |
| <img src="screens/scan-off.png" width="210"><br>SCAN, before ENTER | <img src="screens/scan.png" width="210"><br>SCAN | <img src="screens/scan-name.png" width="210"><br>A watched device |
| <img src="screens/system.png" width="210"><br>SYSTEM | <img src="screens/system-find.png" width="210"><br>...filtered | <img src="screens/system-time.png" width="210"><br>A field |
| <img src="screens/channel-kind.png" width="210"><br>New channel | <img src="screens/channel-key.png" width="210"><br>A key, shown once | <img src="screens/channel-remove.png" width="210"><br>Removing one |
| <img src="screens/system-reset.png" width="210"><br>Factory reset | <img src="screens/diagnostics.png" width="210"><br>Diagnostics | <img src="screens/airlog.png" width="210"><br>Air log |
| <img src="screens/eventlog.png" width="210"><br>Event log | <img src="screens/toast.png" width="210"><br>Feedback | <img src="screens/repeater.png" width="210"><br> |

To make these again: `tools/rift2/sim/build.sh`.

## What has not been verified

Said plainly, because the classic project's rule is to say it.

- **Nothing here has run on a T-Deck.** It compiles for one (`LilyGo_TDeck_rift`,
  0 warnings from its own code), the same sources pass 123 scripted checks and 26
  unit tests on a desk, and every screen has been looked at as pixels. The
  device-only paths - `UITask.cpp` and `R2ModelDevice.cpp`, about 900 lines - have
  been compiled and read, not executed.
- **Partial flushing is new on the wire.** `flushRows()` sends a band of rows with
  the same Adafruit call the full frame used; that it behaves on this panel at
  40 MHz for a band is expected, not measured. Diagnostics has the rows that
  will say: *Rows sent*, *Bus held per frame*, *Draw and compare*.
- **How the type reads in sunlight** is a judgement from renders. The palette is
  computed (`tools/rift2/palette.py --check`); the weight of the body font at arm's
  length outdoors is not something a simulator can say. The generator takes the
  weight as one number if it needs to be heavier.
- **PSRAM for the UI's own state** is a choice made from the classic build's
  notes, not from a heap reading.
- **Speaker pins** are as unverified as they were.

The first hour on hardware should be: boot, type, send; read Diagnostics; SCAN on
and off twice; a channel added and removed; then a day in a pocket.
