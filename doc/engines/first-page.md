# How much layout has to precede the first page?

Hybrid opens a new book without a saved position with a two-page layout target
on every host. The budget counts estimated text. A cover with one visible page
can start preparing the next item at first show. Normal slices retain their
25-page target. Set `KOBALT_OPENING_PAGES=0` to compare with the old budget
or supply a positive target smaller than the normal slice. The first retry aims for at least eight
pages before normal growth resumes.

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

### Reopening at the end of a chapter

The hybrid engine groups a saved passage with nearby EPUB items that
fit the existing opening budget, even with a known body size or font
normalization turned off. This works without a retained session. If the
next item does not fit, the normal turn preparation still applies. The
reader now preserves individual taps that pass the input filter in order.
Key repeats still replace the pending key direction.

### Chapter information on a turn

The reader updates the current chapter and progress on every turn. Blaze
resolves the starting pages of the loaded spine items once per layout.
The contents and statistics graph can reuse their book page numbers while
the layout, ordered destinations and page estimate remain the same.

On the Clara BW, a burst can still outrun the display. The GUI can wait
for an earlier refresh even when the next page is ready. A short render
time alone cannot tell you whether the reader kept up with the taps.

## Background pagination

Hybrid refines provisional page counts before building a cold whole-book
layout. The worker can pause layout, word counting, chapter indexing and
cache restoration to let a turn through. A prepared page image can still
leave work for the turn, including chapter selection and progress estimates.

Blaze lets HarfBuzz kern complete runs. Looking up individual pairs can
duplicate work when the result needs validation or a second shaping pass.

## Run the opening probe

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

A dedicated probe build accepts PROBE_SHAPING_MASK for fast-shaping layouts.
The bits are pair kerning (1), word widths (2), word pairs (4), and the
plain joiner (8). Compare 15 with 14 to retain HarfBuzz kerning and disable
only Blaze's pair shortcut. Typical commands on the device are

```sh
PROBE_SHAPING_MASK=15 ./kobalt-opening-probe moby.epub --full
PROBE_SHAPING_MASK=14 ./kobalt-opening-probe moby.epub --full
```

### Chapter handoff probe

On the Clara BW, run `kobalt-opening-probe --handoff` with the Amaron
fonts in the working directory. The probe opens a synthetic two-chapter
EPUB at 1072 × 1448 with 17 pages per chapter. It simulates a tap at a
cancellation check and times through the destination bitmap. The probe
supplies the turn direction directly, without the UI or panel refresh.

### Longer spine item

Run `kobalt-opening-probe pg2701-epub3.epub --handoff` with and without
`--cancel` to compare interruption and takeover in the same binary.
The backward crossing goes from the start of spine item 2 to the last
slice of item 1. The forward crossing leaves the cover for item 1.

## Check rapid turns

For a cold comparison, disable Home book preparation in both test builds,
reboot, and verify the skip in diagnostics. Open a passage two turns from
the boundary. Detect the saved text in the framebuffer, wait 100 ms and
send eight taps spaced 320 ms apart. Check the sequence of rendered pages
and the final passage. Compare the time from delivered turn to software
paint separately from the time to show the book. A queued turn can lack
its own paint timer, so do not equate timer count with pages turned.

Measure input dispatch, engine work and display refresh separately. Compare
the source event time with delivery to the reader to catch delays before
rendering starts. Check both the crossing and the turns on either side.
