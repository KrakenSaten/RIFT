# RIFT — Radio Intelligence & Field Terminal

A custom firmware UI for the **original LilyGO T-Deck**, built on
[**MeshCore**](https://github.com/meshcore-dev/MeshCore) by
**Scott Powell** ([rippleradios.com](https://rippleradios.com)) and the MeshCore
contributors.

> RIFT is only a user interface. Every part that makes the radio work — the mesh
> protocol, routing, encryption, the SX1262 and RadioLib integration, the board
> support — is MeshCore's work, used unmodified. All credit for that belongs
> upstream. If MeshCore is useful to you, support it:
> [buymeacoffee.com/ripplebiz](https://buymeacoffee.com/ripplebiz) ·
> [Discord](https://meshcore.gg) · [docs.meshcore.io](https://docs.meshcore.io)

RIFT turns the T-Deck into a standalone mesh terminal: read and write MeshCore
messages using the physical keyboard, with no phone or companion app involved,
plus passive Wi-Fi/BLE situational awareness, a view of the mesh topology, and
enough repeater administration to log in, read a repeater's stats and telemetry
and run a command on it from the device itself.

**Free, and it will never cost anything.** No licence fee, no paid tier, no
unlocked features, now or later. That is not only an intention: RIFT is MIT
licensed, and an MIT grant cannot be withdrawn from anything already published — so
every version you can download stays free to use, modify and redistribute even if
this repository disappears tomorrow. The same licence lets anyone else sell or
rebrand it, which is the price of it being genuinely open, and is fine.

If you want to send money somewhere, send it
[upstream](https://buymeacoffee.com/ripplebiz) — MeshCore is the hard part.

Upstream's on-device UI is a status display — it shows an unread count and
previews incoming messages, but cannot compose. Writing a message normally means
pairing the node to a MeshCore client over BLE, USB or Wi-Fi: the
[web app](https://app.meshcore.nz),
[Android](https://play.google.com/store/apps/details?id=com.liamcottle.meshcore.android)
or [iOS](https://apps.apple.com/us/app/meshcore/id6742354151) apps, or
[meshcore-cli](https://github.com/fdlamotte/meshcore-cli). RIFT replaces the
on-device UI with one built around the keyboard the T-Deck already has, so no
second device is needed.

<p align="center">
<img src="logo/bootscreen.png" alt="RIFT boot screen: the RIFT wordmark, RADIO INTELLIGENCE / &amp; FIELD TERMINAL, and a progress bar reading Formatting SPIFFS — 1-2 min, not a hang" width="520">
</p>
<p align="center">
<sub>The boot screen. The status line appears only when SPIFFS actually needs
formatting, which takes one to two minutes.</sub>
</p>

---

## RIFT 2

`LilyGo_TDeck_rift` now builds **RIFT 2**: a redesign of everything you see and
touch - a new renderer with anti-aliased type, a new way of getting around, new
screens - over the same MeshCore stack, the same RIFT services and the same files
on the device. [`design/rift2/`](design/rift2/README.md) has every screen, the
reasoning, and what has and has not been verified.

<p align="center">
<img src="design/rift2/screens/home.png" width="320" alt="RIFT 2 HOME: mesh state and twenty minutes of traffic above the conversation list">
<img src="design/rift2/screens/thread-public.png" width="320" alt="RIFT 2: a channel conversation">
</p>
<p align="center">
<img src="design/rift2/screens/mesh.png" width="320" alt="RIFT 2 MESH: hop histogram, node list and the selected node's route">
<img src="design/rift2/screens/menu.png" width="320" alt="RIFT 2: the menu, opened with SPACE">
</p>

| Key | Does |
|---|---|
| Roll up / down | Move |
| Roll left / right | Next space, next conversation - or the caret while typing |
| Click or ENTER | Open, or send |
| BACKSPACE | Delete; go back when there is nothing to delete |
| SPACE on an empty line | The menu: everything the device can do, by typing |
| Double click / long press | Home / the menu |

**It has not yet run on hardware.** It compiles, and the same sources pass their
tests on a desk; the pictures are its own frame buffer. Until it has been lived
with, the 0.9.x UI described in the rest of this page still builds as
`LilyGo_TDeck_rift_classic`, reads and writes the same files, and is the way back.

---

## Contents

GitHub renders an outline for this page; the other documents are:

| File | What |
|---|---|
| [`BUILDING.md`](BUILDING.md) | Toolchain, environment traps, commands, CI |
| [`ARCHITECTURE.md`](ARCHITECTURE.md) | How it fits together, and why each awkward part is that way |
| [`HANDOFF.md`](HANDOFF.md) | What the code does not say: measurements, protocol facts, open items |
| [`design/rift2/README.md`](design/rift2/README.md) | RIFT 2: every screen, the design, the architecture, what is unverified |
| [`design/DESIGN-REVIEW-2026-09.md`](design/DESIGN-REVIEW-2026-09.md) | The classic (0.9.x) design reference — measured palette, the RGB565 constraint, what is still open |
| [`design/DESIGN-HANDOFF.md`](design/DESIGN-HANDOFF.md) | The original handoff it grew out of |

---

## Flashing a device

### → [**krakensaten.github.io/RIFT**](https://krakensaten.github.io/RIFT/) ←

**The browser flasher. Nothing to install.** Plug the T-Deck in, press the button,
done. **Chrome or Edge on desktop only** —
it uses [ESP Web Tools](https://esphome.github.io/esp-web-tools/) over WebSerial,
which Firefox and Safari do not implement.

The page is built and published by `rift-release.yml` on every `v*` tag, from the
same binary attached to the release, so it cannot drift out of step. A manual run
of that workflow publishes an unreleased `dev-<sha>` build under
[`/RIFT/dev/`](https://krakensaten.github.io/RIFT/dev/) instead, and never
touches the root.

### Or by hand

With the `*-merged.bin` from the
[releases page](https://github.com/KrakenSaten/RIFT/releases):

```bash
python -m esptool --chip esp32s3 --port COM5 write-flash 0x0 rift-merged.bin
```

Those are esptool 5 command names; esptool 4, which PlatformIO bundles, uses
`write_flash`. Going through `python -m esptool` works on both.

Building from source instead? See [`BUILDING.md`](BUILDING.md).

### Before you flash — two things worth knowing

<details>
<summary><strong>Your identity survives an upgrade, but not a chip erase</strong></summary>

The merged image spans offset 0 to roughly `0x19d000` — bootloader, partition
table, boot selector, application. The SPIFFS partition holding the MeshCore
private key sits at `0xc90000`, well past that, so flashing in place keeps your
identity, contacts and channels. NVS at `0x9000` does fall inside the image and is
erased, but that holds Arduino-side preferences rather than anything MeshCore
needs.

A **full chip erase is a different matter**: it takes SPIFFS with it, and since
RIFT disables MeshCore's private-key export there is no way to back the key up
first or recover it after. Only erase if you intend to become a new node.

**The browser flasher asks before erasing, and it has to.** ESP Web Tools erases
all data by default on what it considers a new install, and it decides that by
asking the device to identify itself over Improv Serial. RIFT does not implement
Improv, so it can never answer — meaning every install would be classed as new and
would wipe the identity, every time. The manifest therefore sets
`new_install_prompt_erase`, which turns that into a question rather than a default.
**Answer no when upgrading a node you already use.**

</details>

<details>
<summary><strong>A first boot on an unformatted partition takes one to two minutes</strong></summary>

The boot screen says so in as many words, because an unexplained pause on a device
with no obvious activity is indistinguishable from a brick — and resetting partway
through leaves the filesystem needing another format anyway.

The line only appears when a format is really about to happen. `SPIFFS.begin()`
formats on mount failure, so RIFT probes first with `formatOnFail` off; a normal
boot mounts immediately and shows nothing.

**There is no progress bar**, despite the design: that format blocks the only
running task for its full duration — `loop()` has not started and the UI task does
not yet exist — and it reports no progress along the way. A bar would either sit
frozen or animate against a guess, and both are worse than a sentence that tells
the truth.

</details>

---

## Hardware

Original LilyGO T-Deck — **not** T-Deck Pro:

- ESP32-S3, 16 MB flash, 8 MB PSRAM
- SX1262 LoRa
- 320×240 ST7789 colour LCD
- Physical QWERTY keyboard (I²C co-processor at `0x55`)
- Trackball (4 directional lines + centre click)
- GT911 capacitive touchscreen at I²C `0x14`
- GPS is optional and varies by unit — the firmware probes for a receiver on
  GPIO43/44 at boot, and SYSTEM reports whether one was found

---

## Screens and controls

Five screens, reached from a nav bar along the bottom. The first is labelled
**RIFT** and is the home screen; the wordmark doubles as the home tab.

| Screen | What it answers |
|---|---|
| **RIFT** | Is the mesh alive around me |
| **NODES** | Who I can reach, and how far away |
| **RADAR** | Is there anything around me, and is that changing |
| **COMMS** | Conversations, channels and direct |
| **SYSTEM** | Settings, and what is this device doing |

<table>
<tr>
<td width="50%"><img src="design/screens/rift-night-2x.png" alt="RIFT home screen in night mode: NO SIGNAL in orange, the wordmark top right, LAST RX / RX PACKETS / USB rows, a twenty-cell activity strip, stored and heard counts, the radio line, a TROPO row, and three buttons with DISCOVER 0-HOP selected" width="100%"></td>
<td width="50%"><img src="design/screens/system-night-2x.png" alt="SYSTEM in night mode: one list headed by the version and uptime, an ACTIONS group with each setting's value right-aligned, then a DEVICE group of readings, with the selected row filled in orange" width="100%"></td>
</tr>
<tr>
<td><strong>RIFT</strong> — the home screen. The strip is one cell per minute, filled when anything was heard.</td>
<td><strong>SYSTEM</strong> — one list, five groups, the same cursor and window as every other list; the thumb at the right edge says where in it you are.</td>
</tr>
</table>

> The device's own pixels, captured over USB with `tools/rift-screenshot.py` and
> shown at 2x. Every `<screen>-night.png` in `design/screens/` is the same, and a
> fresh set is one command.


Night and day are the same geometry with a swapped colour table, toggled from
SYSTEM. The accent keeps its value in both, but on white it may only be a fill and
never text — 3.5:1 either way round, which is why the ink inside an accent fill is
a fixed dark value in both modes rather than white. Reversing white out of the
accent measures exactly as badly as accent text on white; that was a real bug on
thirteen surfaces until 0.9.2.


**Trackball click is Enter** — it selects, activates and sends, the same as the
keyboard's Enter. Screen changes are covered by **rolling the trackball
left/right**, **double-click** (previous screen), or **tapping a nav-bar tab**.
**Backspace** goes one level back out of any sub-view.

| Screen | What it shows | Screen-specific controls |
|---|---|---|
| **RIFT** | Whether the mesh is alive: `ACTIVE` / `IDLE` / `QUIET` / `NO SIGNAL` set large, then how long ago the radio last decoded anything, how many packets it has heard, and the USB/BLE host state. A twenty-cell strip, one per minute, filled when anything was heard, with RSSI and SNR beside its label. Stored and heard counts, the radio line, and a TROPO row that says `none since boot`, `closed`, or `OPEN` with the peak hop count | three buttons — `DISCOVER 0-HOP`, `ADVERT NEAR`, `ADVERT MESH` — with a line explaining the selected one. Trackball up/down chooses, **Enter** runs it |
| **NODES** | Who you can reach and how far away. Each row carries a ten-cell reach scale: cells up to the node's hop count are filled when the route has been seen to work (a path return or an ACK came back through it) and drawn as a dot when the count comes from an advert alone, hollow beyond; the exact count stays in `HOPS`, the age in `AGE`, and a route nobody knows draws ten hollow cells and `?`. Above the list, five bands — `DIRECT` `1-2` `3-5` `6+` `NO ROUTE` — whose tracks are always drawn. Filled freshness marker = heard in the last 30 minutes, hollow = older. The selected node's row grows to three: its route through the repeaters it actually travelled, and what **Enter** does with it | trackball up/down or drag selects a node, or tap one; **Enter** opens what that node can do — a DM for a chat node or room, the control panel for a repeater, a reading for a sensor |
| **RADAR** | Passive Wi-Fi + BLE. The source and state in the heading, the device count set large, three signal-strength bands with one 6×8 cell per device (filled for close and mid, hollow for far, `»` when a row overflows), and a `DEVICE / RSSI / SEEN` list, strongest first, with a filled 5×5 mark on a watched device | **Enter** toggles the waterfall; **N** names the selected device, which also watches it; **S** switches source; **W** opens the watched list; up/down or drag scrolls |
| **COMMS** | MeshCore text terminal — channel strip, message history, compose line. Each row is a time, the sender's name in a colour derived from that name, and a right-hand slot: `N hops` for an incoming message, `√` and the trip time in green once a direct message is delivered, `sending` until then, `no ack` in the accent if it never is. Own messages carry a 2px bar down the left edge rather than being right-aligned, which on 320px costs two pixels instead of half the width of every line | **tap a channel** to switch to it; **Enter** sends, or opens the conversation list when the line is empty; **backspace** deletes; up/down or drag scrolls history by pixel, and the compose line counts characters while you type. Each row of the list carries an unread mark, the channel's colour chip or the sender's colour, `ROOM` where it is a room server, and how long ago it last spoke |
| **SYSTEM** | One list, five groups: `ACTIONS` with each setting's current value beside it, then `DEVICE`, `MESH`, `RUNTIME` and `EVENT LOG` readings — keyboard, touch, GPS, clock, power, USB serial mode, the boot button's raw level, contacts, path cache, tropo, heap, frame and loop timings, last reset, boot timings, and the two newest log lines. The heading is the version and uptime | up/down, drag or tap selects an action; **Enter** activates. Actions: edit node name, add or remove a channel, set a channel's flood scope, path hash size, screen, sound, message popup (off by default), day/night, set time, set the time zone, open the event log or the air log, factory reset. Deleting a channel raises a warning box with `KEEP` selected; **right** then **Enter** deletes |

**An incoming message raises a panel** over whatever you are doing, listing the six
newest with sender and time. **Enter** opens COMMS for the full history;
**backspace** dismisses it and hands back the screen you were on. It does not
interrupt you mid-compose, or while a one-time channel key is on screen.

**Long-press the trackball within 8 seconds of boot** to enter MeshCore's CLI
rescue mode (upstream behaviour, preserved).

### Sending your first direct message

A recipient cannot decrypt a direct message from a node it has never heard an
advert from — it looks the sender up in its contacts and silently drops the packet.
So **send an advert from SYSTEM first**, and confirm the T-Deck appears in the other
node's contact list. Public-channel messages work without this, because channels use
a shared key.

**Setting the clock.** A standalone node has nothing to set its clock from — no
companion app, no GPS fix — so SYSTEM has `Set time`, which shows the current reading
in its own menu row. The field is `YYYY-MM-DD HH:MM`.

**Set `Time zone` first.** The RTC keeps UTC and every stored timestamp stays UTC —
message logs, advert timestamps, ack deadlines — because mesh clock consensus is
defined against other nodes' adverts, and those are UTC. The time zone is a display
offset in quarter hours, so +5:30 and +12:45 are expressible. There is no daylight
saving: the firmware has no way to learn the rule or to be told when a government
changes it, so in spring you set it again.

With the offset in place, **enter local time** in `Set time`: the field is read as
local and converted on the way to the RTC. Entering local time while the offset is
still 0 stores local as though it were UTC, and the mesh will pull it back — the
consensus is comparing your reading against neighbours who are on UTC.

An impossible date is refused rather than corrected — February 30th does not silently
become March 2nd, because you could not see that happen — so check the field before
pressing ENTER.

SYSTEM offers two kinds of advert, and the difference decides whether a distant node
ever hears you:

- **Send advert (neighbours)** reaches only nodes within direct radio range. It is
  the right one in a group standing together, and it puts nothing on the wider mesh.
- **Send advert (whole mesh)** floods, so repeaters carry it onward. This is the one
  to use before a first direct message to someone you cannot see.

If a DM is silently going nowhere, an advert that was only sent to neighbours is the
first thing to suspect.

Configured channels appear as a strip across the top of COMMS — tap one to switch
to it, with the active channel filled. Contacts are not in the strip (there can be
many); press Enter on an empty line for the full picker, which lists every channel
(marked `channel`) followed by contacts, most recently heard first (marked
`direct`). Repeaters and sensors are filtered out — nobody is reading them. When a
contact is the target, the strip shows `DM` and the contact's name sits above it.

Direct messages show delivery state (`...` → `ACK 1.2s`, or `no ack` on timeout).
Channel messages show none: they are always flooded and carry no acknowledgement,
so there is nothing truthful to display.

---

## How this was built

The RIFT code in this fork was written by an AI assistant (Claude), directed and
supervised by **mstr** ([KrakenSaten](https://github.com/KrakenSaten)), who
specified the work, tested every change and is accountable for what ships here.

That supervision is not a formality. The AI cannot flash a board or watch a radio,
so nothing was accepted on the strength of "it compiles" — each change was flashed
to physical hardware and verified before being committed. Several things the AI got
wrong were caught exactly there:

- it used a USB API that only reports true once a host *opens* the serial port, so
  "keep the display on while charging" silently never worked
- it parsed the touch controller using the datasheet's byte layout instead of the
  one the hardware actually returns, giving impossible coordinates
- it assumed keyboard and trackball pin behaviour that the hardware contradicted,
  three separate times
- it assumed a key that emits nothing could host a feature, until the raw byte was
  put on screen and disproved it
- it wrote documentation stating as fact things this device disproves

Where its assumptions and the hardware disagreed, the hardware won — and the
diagnostics on the SYSTEM screen exist because of it.

**MeshCore itself is not AI-written.** The protocol, routing, encryption and radio
drivers are the upstream project's work by human authors; see the credit above.

---

## Known limitations

Honest list. Each of these is a deliberate trade-off, not an oversight.
[`ARCHITECTURE.md`](ARCHITECTURE.md) has the reasoning behind the first two.

**BLE is never de-initialised.** `BLEDevice::deinit()` panics in this ESP32 Arduino
core when a scan has recently been active. After the first visit to RADAR the BLE
stack stays initialised and idle until reboot, holding its heap. It transmits
nothing in that state.

**Message history holds 48 messages** and is persisted to SPIFFS, so it survives a
reboot. Older messages fall off the end; MeshCore itself stores none, so nothing is
recoverable beyond what this ring holds.

**Nordic characters are typed by double-tapping a vowel** in COMMS, which opens a
picker. A long press cannot be used: this keyboard reports no key-up, so a hold is
indistinguishable from a tap. Incoming UTF-8 is mapped to CP437 for display, with
the two glyphs the font lacks synthesised by the driver.

**Emoji are approximated or shown as a block.** Invisible code points are dropped
and consecutive unmappable ones collapse to one block, so a heart with a variation
selector is one glyph rather than two squares and a ZWJ family is one rather than
five. Where a genuine equivalent exists it is used — hearts, notes, suits, arrows,
and ASCII emoticons for the unambiguous faces. Everything else stays a block on
purpose: CP437 has no emoji, and putting a smile where someone sent a sobbing face
would be worse than admitting the glyph is missing.

**The COMMS conversation list holds 96 entries.** Configured channels are listed
first so they are never crowded out, then every conversation that actually has
history, then the remaining contacts most-recently-heard first. That order matters:
being heard recently is not the same as being someone you are talking to, and
sorting only by the former once pushed an active conversation off the end of the
list entirely. If contacts have to be cut the list says so rather than hiding them
silently — and what is missing is only people you have never written to.

**RADAR data is cleared when you leave the screen.** Stale channel occupancy
presented as current would be actively misleading.

**The waterfall is not a spectrum analyser.** The ESP32 gives no access to raw RF.
What is plotted is observed 802.11 activity — the strongest signal seen per channel,
one row per sweep.

**No per-node signal strength in NODES.** Adverts are cached without RSSI, so the
screen shows hop distance and recency — a filled marker for heard in the last 30
minutes, hollow for older — rather than link quality. Freshness is deliberately
carried by shape rather than by a grey level: reflected light outdoors lays a veil
over the panel and the darker steps of a grey ramp collapse into each other.

**Keyboard arrow keys are unreachable.** `TDeckKeyboard` discards bytes above 127,
which is where the arrow codes live. The trackball provides directions instead, so
this has not mattered in practice.

**Uploading over USB needs the image split.** A long write fails part way through,
and the threshold is the transfer length rather than the flash address. Use
`tools/rift-flash.py`, which derives the split from the image size and retries a
failed chunk. The cause is still unknown — see `BUILDING.md`.

**An upstream bug is worked around here**, not fixed: the RTC probe leaves the I²C
bus unusable, which cost 243 seconds of boot until the bus was restarted after it.
Boot is now 5.1 seconds. Why the probe does that is still not established — see
[`ARCHITECTURE.md`](ARCHITECTURE.md).

---

## Status

**Current release: 0.9.5** — set by the `RIFT_VERSION` build flag and shown on the
boot screen and SYSTEM, alongside the MeshCore version it is built on. Deliberately
0.x: it works and is verified on hardware, but it has had no external users and the
limitations above are real.

`FIRMWARE_VERSION` is left as upstream MeshCore's, since that string is reported
over the companion protocol next to `FIRMWARE_VER_CODE`.

Every screen from the original design concept is implemented and verified on
physical hardware. Resource use: 67.0 % of internal static RAM (219,484 of 327,680
bytes) and 26.0 % of the 6.5 MB app partition. 395 native tests across ten suites.

Worth knowing where that RAM goes: MeshCore's contact table is `MAX_CONTACTS` 350
plus 8 anonymous slots at 184 bytes each — 65.7 KB, or a fifth of the chip's 320 KB,
statically allocated whether it holds one contact or all of them. It is the single
largest
item in the firmware.

**0.9.5** is a review round. Someone read the firmware and wrote up what it should do
next, and this is most of it.

The two that change daily use are in COMMS and NODES. A draft now belongs to the
conversation it was typed in — the compose line used to keep whatever was in it when
you switched target, so a reply meant for one person could be sent to another by a tab
press and an Enter, with nothing on screen having changed to say so. And NODES can be
searched: type and the list narrows, by name anywhere in it or by the front of a key.
Sixteen nodes can be marked as favourites, which sort to the top, survive a reboot, and
are listed from the contact table even when they have not been heard since boot —
which is exactly when you are looking for one.

ENTER on a node now opens a card rather than acting. The round trip of the last
delivered message had been recorded since acks were tracked and never drawn; the
outbound route the device would actually send through had never been on screen at all.
Both are on the card, next to the advertised route they usually agree with.

SYSTEM gained two rows, and one of them settled an argument. `FRAME` says what a full
repaint costs: 40.7 ms, against the 30.7 ms of SPI clock the number had been reasoned
from, with the missing 10 ms being the PSRAM read. At roughly one repaint a second that
is 4.1 % of the time with the bus held away from the radio. `LOOP` says how long the
main loop takes to come round.

Underneath, `UITask.cpp` went from 10,989 lines to 9,763. The message log and the RADAR
service are their own files now. The first two moves are byte-for-byte and can be
checked by diffing; the third moves who owns the scan lifecycle and could only be
checked on hardware.

Three bugs surfaced by looking rather than reasoning. Route labels were the one place
on screen that skipped the UTF-8 translation, so a repeater with a Norwegian character
in its name drew its bytes raw — as long-standing as the route row itself. `LOOP` first
reported 841 ms, which turned out to be the screen dump used to read it. And the message
log's save was documented as not scaling with entry count: at 96 entries it costs 569 ms
against about 303 ms at 48, with the write going from 1-2 ms to 137 ms. The review
suspected that and the code denied it.

**0.9.4** is what a session of actually using the device asked for. The new-message
popup carries the colours the rest of COMMS uses - a channel in its channel's colour,
a person in the one their name hashes to - resolved by the same helper the history
uses, so a conversation cannot be one colour in the popup and another in the record.
The contact table keeps its last slots for infrastructure: past 200 stored contacts a
chat node is no longer added, because a person can be re-added on demand and a
repeater is a route that cannot. The home screen's activity strip is drawn from its
own per-minute counters on a fixed ladder, replacing one derived from a 64-entry ring
and scaled to the busiest minute in the window - that version redrew every bar
whenever the peak moved, and lost its oldest bars to eviction above 3.2 packets a
minute. Clock, date and uptime moved onto the home screen with a SET button beside
them, and every displayed time now carries a settable UTC offset while every stored
one stays UTC. SYSTEM gained a factory reset, behind the same confirmation shape as
deleting a channel.

**0.9.3** is the September review and redesign round, and what the device asked
for once it was in use again. Room servers work from the device: a room is named
as one in COMMS with its login state beside it, Enter on a draft logs in first when
it has to (a blank password re-admits a member), a late reply or a pushed post
counts as the login it proves, and posts carry their author. The air log shows
whole messages wrapped over as many rows as they need, the channel code of every
group packet - decoded or not - and the flood scope a packet came under, named by
recognising its transport code against the keys this node holds. The clock follows
the mesh: the median of recent adverts steps it when three nodes agree it is off by
more than ninety seconds, so a flash no longer leaves it hours late until a GPS fix.
The tropo alert is a shape rather than a colour, with the last opening and its
peak; the diagnostics readings move one level down on SYSTEM; add, remove and scope
for channels live in the COMMS conversation list; the home screen's activity strip
is a per-minute bar graph. Screenshots come from the device's own frame buffer over
USB, sub-screens included.

The redesign itself (`design/redesign-2026-09/`) was built in three passes. One shared system: a window
pattern with a thumb at the right edge for every list, row text stopping at 314,
the accent reduced from seven meanings to four (active tab, selection, warning,
wordmark) with unread and own-message marks in the foreground colour and overlay
frames in the rule grey, and a day-mode green moved away from the two channel
colours it sat on. NODES on a 14-row grid with confirmed and unconfirmed routes as
two cell forms; RADAR with a source-and-state heading, a `DEVICE / RSSI / SEEN`
list and new keys; COMMS with `√` for delivered and a character count; SYSTEM as
one list with five groups and a loss warning in one form; the home screen with a
per-minute activity strip instead of an animation. Plus, from the review that
preceded it (`REVIEW-2026-09-03.md`): the I2S clock off GPIO0 (every boot had been a rescue boot), the
touch calibration applied, the transport-packet path length read from the right
byte, migrated log entries evictable, regions requests reaching routed repeaters,
the advert cache size back to upstream's in stock builds, and screenshots from the
device's own frame buffer over USB.

**0.9.2** acts on a design review. The central finding was a rule that forbade
nothing: "on white the accent may only be a fill with white reversed out of it"
describes the same pair of colours in the other order, and contrast is symmetric —
so thirteen surfaces drew the selected row as the least readable row on the screen.
Also a reach scale on NODES in the 23 character cells each row was spending on
nothing, all five held-back conversation-list improvements, a nav marker that had
never sat under its own label, and a hop count COMMS was drawing twice per row. No
colour value changed: the palette was re-derived, the tables were wrong in four
ways, and `tools/palette-check.py` now generates them.

**0.9.1** rebuilds the alert audio after four faults that hid each other — the last
being that this board has no amplifier enable pin, so stopping the I²S clock sleeps
the amp — colours COMMS by sender rather than by channel, and makes the touchscreen
scroll every list.

**0.9.0** adds repeater control: log in, read the stats, ask for telemetry, run a
command from a menu rather than typing it on this keyboard. Plus a flood scope per
channel, a regions request so scopes can be discovered rather than guessed, and a
tropo detector that notices when a run of unusually deep paths says the mesh has
stretched.

**0.8.2** hardens the companion parser against six handlers that acted on bytes the
host may not have sent, and makes `rift-flash` compare the whole image against
flash before claiming success — because per-chunk hashes had reported success on a
flash the device was not running.

**0.8.1** closes all ten findings from an external code review, adds transmit rows
and a duty-cycle budget to the air log, and fixes a release pipeline that stamped the
RIFT tag as the MeshCore version.

**0.8.0** rebuilds COMMS around conversations rather than one mixed stream, adds
alert tones for messages and proximity, puts the wordmark on the RIFT screen, and
gives the home screen a discover-repeaters action.

**0.7.0** rebuilds NODES, splits SYSTEM into two pages, adds a proximity watch on
RADAR and a live RX log, and closes a bounds check on remote mesh input.

**0.6.0** colour-codes channels, adds an event log under SYSTEM, and fixes the node
data underneath NODES: the path cache evicted by wall clock, so a node whose RTC was
never set - RIFT's own case - cached exactly one neighbour however many it heard.

Release notes for every version, in full, are on the
[releases page](https://github.com/KrakenSaten/RIFT/releases). Each tag carries its
own, so they are not repeated here.

---

## Upstream MeshCore

RIFT is a fork of [MeshCore](https://github.com/meshcore-dev/MeshCore), created by
**Scott Powell** (rippleradios.com) and developed with contributions from well over
a hundred people — see the
[contributor list](https://github.com/meshcore-dev/MeshCore/graphs/contributors).
MIT licensed; `license.txt` is unchanged.

To be clear about the split: MeshCore is the hard part. Multi-hop routing, the
packet protocol, encryption, ACK handling, path discovery, the radio drivers and
support for dozens of boards are all theirs, and RIFT changes none of it. What this
fork adds is a T-Deck-specific user interface and its input drivers.

If you are looking for MeshCore itself, go upstream. It supports far more hardware,
has prebuilt firmware and a web flasher, and actual releases:

- Project: <https://github.com/meshcore-dev/MeshCore>
- Documentation: <https://docs.meshcore.io>
- Flasher: <https://meshcore.io/flasher>
- Community: <https://meshcore.gg>
- Support the work: <https://buymeacoffee.com/ripplebiz>

The rest of this repository is upstream's tree: other boards, the repeater and
room-server examples, the companion protocol, and so on. Useful references:

- [`docs/MeshCore-README.md`](docs/MeshCore-README.md) — upstream's own README:
  prebuilt firmware, the flasher, client apps, and their roadmap
- [`docs/companion_protocol.md`](docs/companion_protocol.md) — frame protocol, and
  the channel key definitions RIFT follows
- [`docs/faq.md`](docs/faq.md) — MeshCore questions unrelated to RIFT

If you want plain MeshCore rather than RIFT, get it from upstream — this fork only
adds a T-Deck UI and does not track their releases.
