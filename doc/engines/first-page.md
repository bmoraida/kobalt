# How much layout has to precede the first page?

Hybrid opens a new book without a saved position with a two-page layout target
on every host. The budget counts estimated text. A cover with one visible page
can start preparing the next item at first show. Normal slices retain their
25-page target. Set `KOBALT_OPENING_PAGES=0` to compare with the old budget
or supply a positive target smaller than the normal slice. The first retry aims for at least eight
pages before normal growth resumes. The measurements below used develop 4a5a448c as the base.

## From tap to paint

1. The Kobo host and shared reader lifecycle prepare the profile, book source,
   settings and saved reading state. A worker can reuse an archive inspection.
2. The opening job validates the publication, checks its fingerprint before
   trusting saved positions, merges settings and binds resources. It can reuse
   a retained engine. A cold open goes through the Blaze adapter.
3. The adapter chooses whole-book or chapter layout according to mode and
   memory. A whole-book open can reuse the document cache. Hybrid normally
   begins with the requested spine item. The importer can read a group of
   items and keeps placeholders for skipped items.
4. Blaze imports the selected markup, resolves styles and fonts, chooses a
   shaping path and lays out text. The usual 25 pages are a character budget
   with extra room to find a safe break. Blaze cuts or extends the layout.
   Shortening this pass still leaves the selected XHTML to import.
5. The reader resolves the requested passage and captures the bitmap, markup,
   links, positions and chapter information. The host presents the frame and
   requests a display refresh. Neighbour preparation and Hybrid's idle
   whole-book pagination can continue after that first frame.

## Clara BW experiment

Firmware 4.46.23852, Qt 5, RelWithDebInfo, 1072 × 1448, 28 px, four Amaron
faces, US English hyphenation. Two in-memory EPUB fixtures each have one
long chapter of 360 paragraphs. Mixed adds headings and italics. Each cell
is a median in milliseconds over six runs per variant, alternating which
variant goes first. The two budgets produced 36 and 12 initial pages.

| Fixture | First bitmap, usual → short | Slowest turn, usual → short | Total through page 40, usual → short |
| --- | ---: | ---: | ---: |
| Plain | 304 → 143 | 147 → 265 | 1464 → 1425 |
| Mixed | 374 → 191 | 181 → 303 | 1624 → 1568 |
| Plain with preparation | 306 → 143 | 33 → 34 | 1473 → 1430 |
| Mixed with preparation | 376 → 192 | 35 → 35 | 1642 → 1579 |

The first timer runs from openResources through image. It excludes ZIP I/O,
host work and display refresh. The slowest turn is the maximum of 39 turns
per run. Preparation calls prepareAhead to completion before each turn, with
no prepainting. Its time counts toward the total. This tests what happens
when background work finishes, without testing actual scheduling on the reader.
All 40 image hashes and source positions matched within each comparison.

LoadDocument stayed near 28 ms plain and 46 ms mixed. Initial render and
column grouping fell from 216 to 55 ms plain and 257 to 77 ms mixed.
The shorter pass also fell below the 60,000-character fast shaping threshold.
With KOBALT_FAST_SHAPING=0 for both, first bitmap times were 235 → 142 ms
and 296 → 192 ms. The budget alone still matters. These results do not
establish which shaping policy wins across fonts, scripts and book lengths.

## Reproduce

Configure a Qt 5 Kobo build with `-DKOBALT_OPENING_PROBE=ON` and build the `kobalt-opening-probe` target.
It is excluded from normal builds. In a temporary writable directory on
the device, put the executable, the four Amaron TTFs and English_US.pattern.
Use the device Qt library directory in LD_LIBRARY_PATH. Run from that directory.

```sh
./kobalt-opening-probe
./kobalt-opening-probe prepared
KOBALT_FAST_SHAPING=0 ./kobalt-opening-probe
```

Rows give fixture, pair index, variant, initial page count, first bitmap,
first two turns combined, slowest turn, total (all four in microseconds),
LoadDocument, first render, cut and extension (milliseconds), and fast shaping.
LoadDocument overlaps the parse timer and first render overlaps pagination.
The desktop chapter-slices test also checks parity and accepts the groups
opening and opening-prepared for timing.

When validating a release, measure tap to first refresh and the first boundary
under rapid input with actual zipped books. Include a short cover chapter,
a long chapter, a saved passage, footnotes and complex scripts. Track time
to exact page count separately. Profile the later layout for repeated work
and test resuming at a safe block boundary before tuning the budget further.

## Zipped EPUB and physical screen

Clara BW, same firmware, viewport and fonts. The source was the Project
Gutenberg EPUB3 of Moby-Dick (pg2701, SHA-256
`3ed3abe693b2a59acfbf49e01043f79b508a3c344cf2667b9586bb17e9af943c`).
The text-first copy removes just the coverpage-wrapper itemref from the
spine in OEBPS/content.opf. Archive data was in /tmp. Each pass creates a
fresh document. Five rounds rotate the first target. Compare within each
experiment. The display and headless workloads have different CPU conditions.

| Target | Initial pages | Bitmap ms | Refresh submitted ms | Driver complete ms | Worst burst turn ms | Turn number |
| ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 25 | 45 | 557 | 568 | 1113 | 242 | 41 |
| 8 | 21 | 307 | 319 | 834 | 442 | 20 |
| 4 | 15 | 273 | 284 | 801 | 403 | 14 |
| 2 | 9 | 245 | 257 | 772 | 397 | 8 |
| 1 | 6 | 231 | 243 | 760 | 410 | 5 |

The first three timings run from engine creation and ZIP inspection through
a direct full-screen GC16 update using the HWTCON driver. No Nickel launch,
Kobalt UI, flash storage latency, or optical measurement. The last columns
come from a separate 50-turn engine burst without any idle preparation or
display waits. All image hashes and source positions matched the 25-page
reference for those 51 pages. Calling prepareAhead before every turn kept
the median slowest of the first 14 turns at 43–49 ms. Its first call alone
took about 12 microseconds on the long chapter and did not expand the slice.

The screen probe deliberately replaces the short layout with a full-size
first slice after submission. This is a feasibility test using layoutSlice(0)
in the probe, outside the shipping scheduler. It redid layout from the start.
All 20 expansions finished with 131–154 ms to spare. Median CPU time to the
bitmap plus expansion, in separate headless runs, was 565 ms at 25, 698 at 8,
667 at 4, 635 at 2 and 624 at 1. Hiding that work costs extra CPU.
Use a short opening budget with normal neighbour preparation for an energy
experiment. Keep the existing interruptible scheduler. Measure energy and
immediate taps in the app before enabling a default.

The original book always starts with a single cover. Driver completion was
about 1.02 s across all runs. Preparing the next spine item with prepareAhead
took 521 ms median. It completed before the driver in 9/25 runs and overran
by at most 7 ms in the others. First turn work after preparation was about
1 ms elapsed versus about 555 ms unprepared. This excludes the next refresh.
The Kobo window calls readerPresented after paint. In the baseline the pre-paint
prepareFirstTurn call in reader.cpp applied only to PocketBook.

## Device probe modes

Pass a local EPUB path as the first argument. Run without other flags for
14 uninterrupted turns, or add one of these modes.

- `--burst` checks 50 turns. The fixture must have at least 51 pages.
- `prepared` completes prepareAhead between turns.
- `--clara-bw-screen` temporarily takes over the awake Clara BW display.
  Leave the reader untouched. The test snapshots the framebuffer in RAM
  and restores it after each full update. It uses a direct driver call
  rather than Nickel presentation. A test failure or intervening update
  can leave the display needing a redraw. Do not run on other devices.
- `--cpu` measures process CPU microseconds to the bitmap, then to expand
  or prepare the next item, plus the total. No display calls.
- `--full` runs the estimate scan and exact build in a fresh process.
  Add `--skip-estimate` to omit the initial scan. This excludes scheduling
  delays, interruptions, the session's published frame and cache writes.

Sweep rows give round, target, initial pages, inspection, first bitmap,
first preparation, first turn, maximum turn (microseconds), worst turn
index and parity. Panel rows give round, target, bitmap, submission,
preparation start and end, driver completion (all microseconds from
opening), and final pages. The image digest in a full run samples every
floor(page count / 10) pages starting at zero. Full rows give estimate flag,
estimate wall ms and CPU µs, build wall ms and CPU µs, parse and pagination
ms, shaping eligibility before overrides, exact count and digest of all
page starts. Hashing and sampling happen after timing.

## Background pagination

The regular Hybrid pipeline refines provisional counts before a cold full
build. On Moby-Dick the scan took 262 ms and a build without the scan took
5295 ms versus 5229 ms after scanning. Skipping the scan alone would save
about 196 ms in this pair and delay the provisional count. The more promising
change is in layout. Word counts, chapter indexes and whole-book starts follow
layout inside prepareFullDocument. Ordinary turns can park and resume that
work. They do not automatically discard it.

A dedicated probe build accepts PROBE_SHAPING_MASK for fast-shaping layouts.
The bits are pair kerning (1), word widths (2), word pairs (4), and the
plain joiner (8). Compare 15 with 14 to retain HarfBuzz kerning and disable
only Blaze's pair shortcut. Typical commands on the device are

```sh
PROBE_SHAPING_MASK=15 ./kobalt-opening-probe moby.epub --full
PROBE_SHAPING_MASK=14 ./kobalt-opening-probe moby.epub --full
```

On Moby-Dick the first pass with masks 15, 9 and 11 took 5.23–5.26 s.
Masks 14, 8 and 0 took 3.73–3.76 s. The common difference is pair kerning.
Blaze can shape without kerning, look up individual pairs, validate against
full shaping, and shape again on failure. The experiment isolates the
combined cost of that path. It does not identify which step dominates.

Two comparisons per book, with run order reversed. Each cell reports the
mean of the pair. Times exclude the preliminary estimate scan.

| Original EPUB | Exact pages | Full build seconds, 15 → 14 | Process CPU seconds, 15 → 14 | Layout seconds, 15 → 14 |
| --- | ---: | ---: | ---: | ---: |
| Moby-Dick | 721 | 5.22 → 3.74 | 5.18 → 3.72 | 4.79 → 3.34 |
| War and Peace (pg2600) | 1921 | 15.55 → 10.79 | 15.45 → 10.74 | 13.86 → 9.12 |

All page-start digests and sampled bitmap digests matched within each book.
The War and Peace archive SHA-256 was
`c856e9e16693084763aa3fd68f1b1b6dbc41123db6c1e5bb48af78302f2f921e`.
Check other fonts and scripts before changing the shaping policy. USB power
and process CPU clocks give no direct measure of battery energy.

For text, test a target of two next in the app. It traded 12 ms of display
latency versus one for three extra turns before the unprepared stall. With
mask 14 the median opening CPU cost was 249 ms versus 431 ms at 25. An
immediate rebuild took the total to 500 ms. Keep that rebuild out of the
default path. For a cover, prioritize the next spine item during refresh.
The screen and timing probes ran outside the installed app.

## Turning during chapter preparation

Forward preparation starts with two turns left in the current unit,
or closer to the end if the reader opens there. It follows
the same page flow as a turn, including hidden nonlinear pages. Slice
extension and drawing the neighboring pages still run first.

The worker can finish a chapter for the immediately following turn when
that turn crosses into the chapter being prepared. The old frame still
expires. The new frame adopts the prepared document through the usual
range, size and settings checks. An ordinary forward turn inside the
unit parks an unfinished import at a safe checkpoint. Only that forward
turn can retain it. The import thread gives up the engine while parked.
A reversal, another revision or a revoked source can discard it.

Keep the imported chapter private until it opens successfully. Wait
until the last page to draw its preview and prepare the chapter indexes.
An interruption during preview can otherwise cost the entire import.

### Rapid turns on the Clara BW

On firmware 4.46.23852, reboot between runs to avoid reusing a complete
layout. From Home, open the same saved passage of *War and Peace*, eight
turns from the next chapter. Start ten forward taps 700 ms after the
opening tap, holding each for 65 ms. Reverse to check the original text
and position. Record the input source timestamp, the page number painted,
and the chapter import events. Match the destination page to its intended
tap, since a queued tap can arrive before an earlier page paints.

Times below are milliseconds from press to Kobalt's software paint,
using the smallest observed input clock offset for each run. They exclude
the remaining panel refresh. These are individual runs on one passage.

| Tap interval | Preparation | Third from last | Penultimate | Last | Next chapter |
| --- | --- | ---: | ---: | ---: | ---: |
| 320 ms | Original | 160 | 171 | 160 | 282 |
| 320 ms | Start on penultimate, restart | 120 | 128 | 133 | 262 |
| 320 ms | Start on penultimate, resume | 132 | 127 | 126 | 165 |
| 320 ms | Start one page earlier, preview on last | 121 | 122 | 115 | 156 |
| 250 ms | Original | 260 | 323 | 363 | 795 |
| 250 ms | Start on penultimate, resume | 219 | 315 | 370 | 640 |
| 250 ms | Start one page earlier, preview immediately | 155 | 146 | 195 | 420 |
| 250 ms | Start one page earlier, preview on last | 154 | 150 | 183 | 238 |
| 250 ms | Same build after another reboot | 158 | 137 | 176 | 230 |

The original 250 ms run and the penultimate resume run each ended one
page short after ten taps. Those builds buffered a single pending direction.
Sampling the GUI thread showed the display controller waiting for a
refresh while taps accumulated. The early preview run opened the next
chapter twice. Waiting until the last page to preview kept the import
and painted all ten pages in order in both 250 ms bursts. Both also
recorded one successful import with one pause. Of the 238 and 230 ms
crossings, input delivery accounted for 174 and 173 ms. Kobalt took
58 ms and 57 ms from its turn timer to paint. The remaining difference
includes work between input logging and starting the timer. The last
tap of the burst took 294 and 308 ms to paint, so sustained input can
still outrun the display.

### Reopening at the end of a chapter

The hybrid engine groups a saved passage with nearby EPUB items that
fit the existing opening budget, even with a known body size or font
normalization turned off. This works without a retained session. If the
next item does not fit, the normal turn preparation still applies. The
reader now preserves individual taps that pass the input filter in order.
Key repeats still replace the pending key direction.

For a cold comparison, disable Home book preparation in both test builds,
reboot, and verify the skip in diagnostics. Open a passage two turns from
the boundary. Detect the saved text in the framebuffer, wait 100 ms and
send eight taps spaced 320 ms apart. Check the sequence of rendered pages
and the final passage. Compare the time from delivered turn to software
paint separately from the time to show the book. A queued turn can lack
its own paint timer, so do not equate timer count with pages turned.

On the Clara BW the first delivered turn came 203 and 209 ms after
the reader appeared. On the old build, opening took 1,648 ms and the
second turn took 772 ms. With the shared opening window, opening took
1,720 ms and the second turn took 122 ms. The next turn took 277 ms,
including 179 ms capturing chapter information. All eight turns reached
the expected passage in both runs. These are individual runs, not a
prediction for different EPUB layouts or devices.

### Chapter handoff probe

On the Clara BW, run `kobalt-opening-probe --handoff` with the Amaron
fonts in the working directory. The probe opens a synthetic two-chapter
EPUB at 1072 × 1448 with 17 pages per chapter. It simulates a tap at a
cancellation check and times through the destination bitmap. The probe
supplies the turn direction directly, without the UI or panel refresh.
Six runs per build in alternating pairs gave these medians in milliseconds.

| Simulated tap | Back before | Back after | Forward before | Forward after |
| --- | ---: | ---: | ---: | ---: |
| No preparation | 109 | 109 | 125 | 126 |
| 40 ms into preparation | 112 | 70.5 | 127 | 85.5 |
| Chapter loaded, before preview | 110 | 17 | 32 | 33 |
| Preview complete | 1 | 1 | 1 | 1 |

Page starts and bitmap hashes matched in all 96 crossings. Forward
preparation already kept the opened chapter at the pre-preview check.
The backward path used to discard it and open the same chapter again.

### Longer spine item

Run `kobalt-opening-probe pg2701-epub3.epub --handoff` with and without
`--cancel` to compare interruption and takeover in the same binary.
The backward crossing goes from the start of spine item 2 to the last
slice of item 1. The forward crossing leaves the cover for item 1.
The archive SHA-256 was
`3ed3abe693b2a59acfbf49e01043f79b508a3c344cf2667b9586bb17e9af943c`.

The table gives medians of four runs per mode in alternating pairs with
no other transfers. Wall time starts at the simulated tap and ends when
the bitmap and both chapter lists are ready. CPU time includes the work
before the tap. Both use milliseconds. The page keys matched throughout.

| Tap | Back wall | Back CPU | Forward wall | Forward CPU |
| --- | ---: | ---: | ---: | ---: |
| 40 ms into preparation | 511 → 472.5 | 549.5 → 511 | 405.5 → 367 | 445.5 → 406.5 |
| Chapter loaded | 508 → 165 | 853 → 512 | 55 → 55 | 406 → 405.5 |
| Preview complete | 1 → 1 | 511 → 513 | 1 → 1 | 405 → 406 |

One earlier backward sample was 907 ms during a package transfer. Its
cause is unknown. The four isolated repeats took 165 ms each. These
measurements exclude input dispatch, frame publication and panel latency.

## Turning just after opening a book

On a Clara BW with firmware 4.46.23852, open *War and Peace* from Home,
turn three pages forward and three back. The saved position is about a
third of the way through a 4,853-page layout. Times end at software
paint. They exclude the panel refresh.

On the first open after a reboot, the second release took about 868 ms
to reach paint. The estimate uses the input event clock aligned to the
preceding touch. The GUI spent about 364 ms in first-use provider setup
after the Recent Books lookup, then waited on a lock. A third tap queued
behind it. With provider matching deferred until the drawer opens, the
second and third releases took 29 and 29 ms in one run and 98 and 33 ms
in another. The background lookups still took 1,087 and 1,196 ms. The
first drawer open paid 189 ms for matching in a separate check.

Reopening the same book exposed a different wait. The engine finished
restoring large cache tables before it let a turn through. Letting it
pause between batches kept the cache hit and let the turn run first.
These times start when Kobalt accepts the input, so they exclude any
delay on the GUI thread before dispatch.

| Reopen | First turn (ms) | Second turn (ms) |
| --- | ---: | ---: |
| Before, run 1 | 352 | 190 |
| Before, run 2 | 314 | 149 |
| After, run 1 | 25 | 121 |
| After, run 2 | 25 | 21 |

These are individual traces. A separate firmware wait remains. With
Wi-Fi down, Nickel's Google Analytics worker queried network state over
Qt D-Bus while the GUI waited about 405 ms on the shared connection.
That trace does not establish that Nickel sent any data.

### Pausing the Google requester

On the same Clara and book, alternate the previous build and the build
with the [Google requester pause](../sync-data.md#google-analytics-while-reading)
twice, restarting Nickel before each set. Keep Wi-Fi off. In each set,
open from Home, turn forward three times and back three, close and
repeat twice. Schedule the first turn 1,250 ms after pressing the book
on the first open and 560 ms after pressing it on each reopen.

The table gives milliseconds from the first page-turn **press** to the
first software paint, including the hold and input dispatch. The press
uses the source event time aligned to the boot clock at the smallest
observed dispatch delay. Using the release alone can miss a stall that
delays the press. The panel refresh is outside this measurement.

| Set | First open | First reopen | Second reopen |
| --- | ---: | ---: | ---: |
| Previous 1 | 316 | 545 | 342 |
| Paused 1 | 143 | 140 | 162 |
| Previous 2 | 125 | 366 | 471 |
| Paused 2 | 132 | 149 | 362 |

Two of the four previous reopens included GUI lock waits spanning at
least 310 ms in scheduler samples. None of the four paused reopens did.
The 362 ms turn still spent 221 ms waiting for the engine. First opens
varied in background work. This small sample does not predict general
opening speed or battery savings.

The paused runs dropped 30 new Google queue entries and prevented three
send calls. Nickel recorded six sessions and 36 turns in its own session
records on each build. In the repeated comparison, each build added 37
seconds to reading time and 12 to the separate type 46 counter. That
counter stayed unchanged on the first open after reboot even though
the session recorded six turns. The bookmark returned to the starting
passage and reading state remained pending for sync. These offline tests
did not exercise a live server or measure network traffic.
