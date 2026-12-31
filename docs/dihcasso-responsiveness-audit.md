# Dihcasso responsiveness audit — native ARM64

Scope: manipulation of rectangles, ellipses and filters, idle work, history,
painting, viewport publication and automatic recovery. This pass adds no tools
or file-format features. Physical latency still needs a native USB run.

## Native evidence

The supplied November 8 log repeatedly starts and cancels recovery while the
document's preview version is unchanged. Individual `file_write` continuation
slices take roughly 136–244 ms. Cancelled attempts range from about 200 ms to
four seconds. Slow-compose records frequently show only tens or hundreds of
microseconds of scene preparation, zero repainted pixels, and much longer wall
time. These records implicate main-loop stalls rather than proving expensive
GPU execution.

`kernel/kernel.c` increments `g_dihos_tick` once per loop. The legacy seconds API
divides that counter by 60. An asynchronous GPU main loop does not guarantee
exactly 60 iterations per real second. Dihcasso's recovery intervals and quiet
periods were consequently based on iteration rate. This is a concrete scheduling
bug and explains why recovery kept interrupting otherwise idle manipulation.

## Changes delivered

| Path | Previous work | Change |
| --- | --- | --- |
| Recovery and slideshow timing | Loop-based seconds | Shared monotonic-millisecond clock, with legacy fallback only for older APIs |
| Recovery eligibility | Five nominal seconds after a commit; cancellation only after I/O started | Five real seconds of mouse/input idle, 60 real seconds between attempts, keyboard preflight before directory/file operations |
| Routine diagnostics | Terminal updates on every drag release and normal recovery transitions | Removed routine input-path logging; retained errors and exceptional slow-recovery reports plus existing kernel diagnostics |
| Viewport patches | Full viewport restored and copied back to the clean cache | Copy only the changed preview rectangle and the previous overlay rectangle |
| Guides and selections | Full viewport image publication | Publish the union of old/new overlay bounds and changed image bounds; preserve erase correctness |
| Blending | General alpha formula for opaque normal pixels | Exact normal/opaque/transparent fast paths, including original rounding |
| History | All 128 layer slots copied on commit/restore and during 100-entry rollover | Copy active layer records and snapshot metadata; retain pixel-patch ownership and undo depth |
| Adjustment/pixelate/redact | Iterate columns outside the effect/damage rectangle | Intersect canvas, effect and damage bounds before the inner loop |
| Per-update render work | A drag could use one render slice and the update could immediately use another | Share the update's elapsed-time budget before advancing another render slice |
| Brush publication | Touch the complete raster image after each event | Publish the actual changed source-pixel rectangle |
| Stationary brush | Request another render even when stroke coverage changed no pixels | No publication or composition request when pixels are unchanged |
| Pixel undo/redo | Touch the complete source image once per history tile | Publish changed history tiles |
| Sliders/scrollbars | Repeat text setting or layout invalidation at stationary input | Update only when values/scroll positions change; avoid no-op slider commits |
| Colour picker | Repeated HSV round trips, palette writes and full layout refresh while stationary | Cache pointer position, preserve starting saturation/value during hue drags and commit changed colours once |

## Verification and measured work

These are native ARM64 Windows tests of the production app sources and renderer
models. They are work counts, not physical Adreno/USB FPS claims.

- Eight existing-square moves at a 452×355 viewport copy **23,328 cached pixels**.
  Previously each dirty redraw copied two complete viewports, before any extra
  cached redraw. Output matches a forced full document/view render exactly.
- A two-layer full-history rollover copies **200 live layer records**, versus
  **12,800 capacity records** previously. Full undo/redo across the rollover also
  restores a pixel edit correctly.
- **196,608 independent source-alpha/opacity comparisons** match the previous
  normal-blend rounding formula exactly.
- A five-pixel brush stroke publishes **five source pixels**. Holding the same
  stroke point does not publish or restart rendering. Undo and redo each publish
  the changed 32×32 history tile, with unchanged final pixels.
- Recovery tests freeze monotonic time while accelerating the legacy frame
  clock. No write occurs before 60 real seconds, retries respect the interval,
  and mouse movement postpones an eligible attempt for five real seconds.
- Stationary picker/slider tests check unchanged colour, image-touch counts,
  text setters, layout validity and history position.
- Existing tests cover six-layer 1200×1600 continuous drags, the supplied cat
  project, shrinking guides, region publication, translucent edges, selection
  clips, filter dependencies, full-render parity, cancellation, project CRC and
  failed-save preservation.

The broad regression script is `tools/test_dihcasso.ps1 -BuildApp`; it executes
ARM64 binaries and builds the ARM64 SACX package. Existing native scene-pressure,
encoder/export, ABI and renderer checks are included.

## Remaining priorities before feature growth

1. **A storage owner and asynchronous request queue.** An in-flight synchronous
   USB transfer can still block a frame, even if recovery is correctly scheduled
   and cancellable between writes. Moving callbacks to another CPU alone is
   insufficient: FatFs volume locks, the shared controller, cancellation,
   completion ownership, terminal logging and other filesystem clients must be
   coordinated. See `parallel-work-pipeline.md`.
2. **Reusable composition below an edited effect.** A prefix/tile cache can avoid
   replaying unchanged photo layers when moving a filter. It must be invalidated
   by lower-layer pixel edits, transforms, groups, masks and spatial dependencies.
3. **Remaining explicitly synchronous commands.** Large fill/gradient,
   flatten/merge and some undo/property actions still complete work before
   returning. They need resumable jobs and stable ownership rather than smaller
   unbounded inner loops disguised as row budgets.
4. **Native latency distributions.** Measure pointer-to-preview latency and
   app/render/USB stage durations separately. A 60 FPS average alone does not
   establish a smooth interaction. The working target is ordinary interaction
   within a 16.7 ms frame, a roughly 2 ms app-work slice, and no passive filesystem
   work during active input. The synchronous USB path currently prevents a hard
   worst-case guarantee.

Preserve exact pixels, project integrity, history depth and cancellation while
reducing work. Do not disable recovery, lower image quality or drop edits to
improve an FPS number.
