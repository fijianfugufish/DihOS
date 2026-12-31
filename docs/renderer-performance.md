# Native ARM64 renderer upgrade

The desktop now has a GPU UI raster path in addition to GPU window composition.
It uses the existing authenticated Mesart solid/textured pipelines; it does not
need new shader binaries or a different public SACX application ABI.

Mesart signer selection is independent of Debug/Release build mode. A configured
release signer takes precedence; otherwise the configured development signer
admits the existing signed runtime in Release builds too. Bundle signatures and
file hashes remain mandatory. With no configured signer, admission still fails.

### Native firmware address-space admission

Compositor error `0x24` represents renderer admission `-36`: VM creation `-6`
with the renderer's `-30` stage offset. This is a firmware mapping audit failure,
separate from signing and GPU draw submission. Lower firmware mappings are now
restricted to EL1 in the inert per-process clone; copy-on-write branches preserve
that restriction on siblings when explicit user pages are mapped. The active
firmware/kernel tables and EL1 physical translations are preserved.

Shared TTBR1 mappings remain audited using effective table permissions. The
lower clone uses bounded, fully private tables when HPD0 disables table-level
guards. The audit checks data and execute access separately, respects the
hierarchical-permission-disable flags, and rejects shared upper layouts
that cannot be isolated using the existing VM contract. A remaining rejection
now prints `EL0 VM inherited-map audit` with the root, level, descriptor and TCR,
plus a renderer address-space stage message, instead of only the combined code.
The ARM64 host test substitutes register reads and checks private page-table
contents; it does not install those tables or execute EL0 on the physical device.

`DPU scan counters discovered (diagnostic; GOP owns presentation)` is emitted
before compositor admission. It confirms display timing discovery; it does not
report a GPU rendering failure or require a separate restriction to be removed.

## Changes

- Retained window views grow in 64-pixel increments. The accelerated backend
  reserves display-sized backing (bounded at 32 MiB per window) so growth changes
  the view/pitch without replacing its live GPU mapping. CPU-only backends keep
  smaller allocations. Small changes repaint local 64-pixel tiles; dragging
  reuses the retained pixels.
- An unchanged window skips local scene resolution, label measurement, sorting
  and rasterization. Text bounds reuse valid raster-cache metrics. Compatibility
  writes through object references and in-place strings are still observed.
- One bounded reverse coverage pass replaces repeated scans of all upper objects.
  Button updates iterate active slots in the original slot-index tie order.
- SACX image-region publication cleans and checks only changed pixels. Existing
  userspace region transactions retain their rectangle through the desktop and
  browser adapters. Unknown transforms and missed revisions repaint conservatively.
- GPU jobs capture solid spans and cached text/image quads, merge adjacent
  compatible geometry, upload retained texture atlases, and submit bounded chunks.
  Circle coverage uses the same integer spans as software. Nearest and bilinear
  image scaling retain the existing sampling cache so appearance stays consistent.
  A reserved atlas palette lets differently coloured solids and text share one
  textured batch in painter order, avoiding a pipeline switch for every button.
- Shell foreground and cursor drawing use GPU jobs before the final flip/publish.
  GPU-owned targets, geometry, and atlases remain unchanged until completion.
  Completed window jobs get a presentation opportunity before further painting;
  dirty windows rotate fairly so continuous animation cannot starve another app.
- Normal resizing retains the same backing, handle generation and GPU address.
  Explicit surface release still removes owned IOMMU leaves before freeing.
  A window beyond its reserved capacity uses the CPU base layer rather than
  replacing a live mapping; it can resume GPU painting when it fits again.

On the first use of a window's primitive families, the renderer builds a CPU
reference and compares RGB pixels after the final GPU fence. New primitive
families trigger another comparison. A mismatch restores the reference and
disables GPU UI rasterization; submission failures also recover through software.
Foreground jobs receive the same validation. This is a runtime guard, not an
exhaustive proof of every color, sampling or clipping combination.

Rotation keeps its exact software path pending native parity verification.
Missing resources and bounded queue/atlas exhaustion fall back to CPU window
painting. The initial atlas stores cached text runs rather than a shared glyph
layout engine. Final display damage currently retains its existing bounding
rectangle; separated screen-damage regions and spatial button indexing remain
follow-up optimizations. CPU pixel work is still required for new glyph assets,
changed scaled-image caches, software-only objects, boot and panic display.

## ARM64 checks

From an ARM64 Windows host:

```powershell
.\tools\test_renderer_arm64.ps1
.\build.ps1 -ProjectRoot . -ArmOnly -KernelOnly
```

The tests execute ARM64 binaries and cover production KGFX rendering, partial
repaint parity, retained allocation/resize, deferred updates, region publication,
button input, broker ownership and atomic transactions, IOMMU slot lifetime, and
GPU command admission. GPU job tests use a software backend, including injected
corruption and foreground/cursor validation. They do not execute Adreno hardware
and do not establish native frame rate. Test filenames containing `hyperv` reuse
production renderer/input fixtures; this suite does not boot Hyper-V.

## USB boot and measurement

Boot the newly built ARM64 kernel through the normal USB deployment workflow.
No USB device is selected or written by the renderer test script.

Inspect `gpu:render-status` and `gpu:ui status`. The UI state is armed before its
first job, active after a pixel comparison succeeds, or failed after a mismatch
or submission error. `gpu:ui off` retains GPU composition while comparing CPU
window rasterization; `gpu:ui on` arms GPU rasterization again. Controls reject
changes while a job owns its resources.

Start with a window smaller than the display, then repeat at larger sizes:

```text
fps on
renderbench start 100 800 600
renderbench status
renderbench idle
renderbench animate
renderbench stop
```

Use 10, 100 and 500 buttons, 800x600, 1920x1080 where supported, and the native
display size. The first second is a warm-up; animation then changes two buttons
every 16 ms. Hover, click, drag and resize the window; close it to return to the
terminal and read its retained report. Repeat the same workload with `gpu:ui off`
and `gpu:ui on`, preserving resolution and effects. Use normal SACX applications
to exercise images, scrolling, text input, overlapping windows and screenshot UI.

The report separates scene preparation, asynchronous GPU UI jobs and final
composition/presentation. Stage p95 values use 250-us histogram buckets, saturating
at 128 ms. A saturated value means at least 127.75 ms, not an upper bound. GPU job
time includes queue/chunk completion; initial validation can add startup work.
Neither stage timings nor their sum measure physical input-to-photon latency.
For continuous interaction, the target remains 60 fps with a 16.7-ms total frame
budget. Native measurements are required before claiming this target is met.

Record UI state, backend availability, native resolution, FPS, scene/job/present
p95, deadline overruns, painted pixels, uploaded/cache-cleaned bytes, draw count
and parity/submission failures. Recheck sustained dragging/resizing, close during
a job, repeated window recreation, atlas pressure and GPU-to-CPU recovery.

## Input timing and DPU buffer retirement

Textboxes (including the terminal input) and the text editor use the monotonic
clock for caret phases and key repeat. The caret toggles every 500 ms; a key
repeats after 500 ms, then at 40 ms intervals. Polling after a stall emits at
most one repeat and schedules the next interval from that poll. The user-window
adapter uses the same delay/interval constants.

DPU flips update shadow source addresses and request a CTL flush. An address
readback is not a completion fence. The compositor retains both scanout buffers
and keeps the frame in flight until both pipe flush bits clear. Only then may it
recycle the previous front buffer, synchronize damage, or count the presentation.
An unacknowledged flip times out after 250 ms and returns to GOP/CPU presentation.
This follows the flush acknowledgement used by Linux's video-mode DPU driver:
https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/msm/disp/dpu1/dpu_encoder_phys_vid.c

The native ARM64 suite exercises elapsed-time input behavior at 10–1,000 polls
per second and a production DPU flip function with modeled register storage.
It checks pending/partial/complete flushes and prevents a second flip from
replacing an unconsumed address. Register models cannot establish actual display
latch timing or prove flicker is gone; verify large-window dragging on hardware.

`gpu:ui status` retains its latest failure diagnostic across benchmark metric
resets: window/foreground pass, either a signed submission error or the first
mismatched pixel's coordinate and expected/actual RGB values. GPU composition
can remain active while UI rasterization uses CPU fallback.

## Composition versus display timing

The FPS overlay separates `Compose` (elapsed composition work before the DPU
latch wait, including CPU foreground and polling) from `Present` (submission to
confirmed presentation, including the DPU latch wait). Neither is a hardware
GPU busy-time counter. The former `GPU` label displayed the latter value, so
adding correct scanout retirement could turn a sub-millisecond reading into
roughly one refresh interval without a corresponding increase in rendering work.
The benchmark's presentation histogram continues to include the display wait.

UI draws supply one fragment vec4 (`u_colour` or `u_tint`). Both signed core
pipelines now explicitly admit that uniform allowance. Previously their requests
admitted zero, causing the driver's uniform configuration to reject UI jobs
before device submission with the combined draw-setup error -2. Ordinary
textured composition still gets its default white tint when no override is given.
Native ARM64 tests exercise the production uniform configuration with both
allowances, custom tint/solid values, default white, and an excessive override.
Native pixel parity remains required before GPU UI rasterization becomes active.

## Final attachment state and alpha

The draw-state encoder emits context state and then reasserts the render-target
attachment using direct register packets. Both writes must preserve the same
blend mode. Forcing the final write to replacement disabled alpha blending even
when earlier context state enabled it; transparent glyph texels could then write
black over a titlebar. The same computed MRT control and blend factors now feed
both writes. Plain composition retains source-one/destination-zero replacement.

`tools/gpu_draw_state_tests.c` runs the production encoder against the staged
textured pipeline reflection and models the final context/direct register state.
It checks transparent titlebar preservation, partial/opaque alpha, and transitions
between blend and replace draws. This extends the software raster backend tests
into the privileged command encoder; hardware pixel parity still decides whether
GPU UI is enabled after boot.

## Stable mappings during window resize

The native log first passed GPU UI pixel verification, then resizing produced a
CB0 translation fault at a render-surface address even though the CPU leaf was
valid. The old growth path released the surface and reused its fixed GPU address
slot with new physical pages. Removing that live remapping step avoids depending
on unproven runtime translation-cache behaviour on X1E.

GPU window layers now reserve aligned display-size backing, including outline
padding, up to the existing 32 MiB surface bound. Their logical dimensions and
row pitch still follow the window. After all frame/UI readers and writers retire,
a resize reconfigures only that view, keeps backing/IOVA/handle generation, and
repaints the new geometry. A changed view resets feature verification. Painting,
cache cleaning, and reference comparisons remain bounded by actual window size.
Seven layers can reserve at most 224 MiB; the IOMMU's bounded page-table budget is
512 pages (2 MiB) to accommodate those reservations and existing boot resources.
Oversized windows use CPU base-layer painting without releasing the reservation.

Native ARM64 tests repeatedly cross growth buckets, verify new edges, preserve
allocation/handle/IOVA, reject invalid dimensions/formats/stale views, and exercise
oversized fallback/resume. These tests model storage and GPU work; native resize
and the actual translation cache still require USB-boot verification.

## Boot-prepared UI mapping pool

Stable window backing alone did not eliminate the native translation fault:
resizing can also fill glyph/image atlases and previously created additional
surfaces after the GPU domain was attached. Native boot now prepares all seven
window reservations and all four fixed atlas surfaces before `gpu_core_init`.
The existing initial-domain enumeration maps them before SMMU/GMU attachment.
Atlas dimensions include the display size plus 128 pixels of padding, rounded to
64 pixels, with a minimum of 1024 and the existing 32 MiB per-surface bound.

After preparation, the UI pool is sealed: window resize, atlas overflow,
eviction, and new window roots cannot create replacement GPU surfaces. Oversized
content uses CPU painting. Partial preparation failure releases its storage
before attachment and seals UI painting off; a runtime `gpu:ui on` cannot retry
allocations. Hyper-V software-only boot does not allocate this pool.

The pool reserves at most 352 MiB across its eleven surfaces, in addition to
frame targets. Page tables have a 512-page (2 MiB) bound. Native ARM64 models
exercise partial-allocation cleanup, sealed fallback, all-four-atlas pressure,
eviction, repeated resize without runtime allocations, and a worst-case initial
translation layout with fifteen 32 MiB surfaces plus 64 MiB of other resources.
Fault logs now identify the owning surface slot, IOVA, physical base and bytes.
Host models cannot reproduce X1E's translation-cache behaviour; native resize
verification is still required.

## Native lower-aperture surface profile

With all UI storage mapped at boot, the first atlas still faulted at IOVA
0x86000000 (surface slot 11). Earlier resize faults were at 0x8000xxxx, whereas
native UI verification succeeded with lower addresses. This evidence points to
an address-range issue; allocation timing alone did not explain the failures.
The exact hardware/firmware cause remains unverified.

The native surface profile now has 28 fixed 32 MiB slots in two banks:
0x46000000–0x60000000 and 0x62000000–0x80000000 (ends exclusive). Shader/uniform
admission ends at 0x46000000; the GMU aperture between the banks remains excluded.
Boot mapping and runtime lookup call one shared address helper. The generic
32-slot surface pool still exists, but slots beyond the native mapped bank
capacity are rejected by this backend. The 15 desktop boot surfaces fit.

This is a conservative profile for the observed device, rather than a claim
about a universal Adreno address-width limit. ARM64 page-table models check every
bank slot, full-size ranges, reserved holes, aliasing and out-of-bank rejection.
Fault output also rereads live context configuration to help distinguish an
address-policy issue from a changed translation setup on subsequent hardware
runs. Startup and resize both still require native verification.

The renderer's kernel-owned command-buffer IOVA is 0x45000000 in this layout,
inside the 0x40000000–0x46000000 control-memory admission range. Its EL0 virtual
address and signed runtime ABI do not change. Compile-time checks and the ARM64
mapping test include that actual command-buffer allocation, in addition to shader,
uniform, surface and GMU ranges.

Dihcasso drag composition (November 2026): new rectangles, ellipses, arrows,
pen strokes and highlighters save the completed background in document-owned
scratch once at drag start. Pointer updates restore the old/new shape bounds
and run the same vector rasterizer, blend and selection/group clip rules over
that background. The completed result is already the committed preview; release
records history without replaying the photograph stack. Unsupported/pending
cases use the ordinary compositor. Scratch allocation failure preserves that
fallback.

Ordinary dirty requests arriving during an incomplete pass accumulate a separate
follow-up rectangle. They no longer reset the active layer/row cursor. Completion
publishes a version before starting the queued pass; explicit document resets
still restart immediately. Raster paint, eraser and clone/heal request their
stroke bounds, with existing spatial-effect dependency expansion. Drag release
no longer drains pending composition synchronously. Selection and region-effect
guides stay cheap; blur/pixelate/redact begin their effect on release. Blur's
snapshot, horizontal rows, vertical columns and output copy are separately
budgeted, and its active parameters remain stable until the pass finishes.

Both the document preview and clean viewport patches use region publication
when available, avoiding whole-image cache cleaning and GPU invalidation.
Viewport guide/mask transitions retain full publication for correct erasure.
The ARM64 Dihcasso suite checks uninterrupted drags over six 1200x1600 raster
layers, all five new vector tools, exact full-render parity, undo/redo, shrinking
geometry, region publication, transform progress and sliced blur. When the local
read-only cat fixture exists it also runs the supplied six-layer cat project.
These are native ARM64 Windows tests; native USB frame timing still needs the
hardware run.

Post-release native investigation: the supplied cat fixture remains unchanged
for 120 idle app updates after square placement, including its visible scene
fingerprint. Selecting it now also issues zero overlay rect/visibility setters
for 120 idle updates: handle hiding/showing no longer repeats every callback.
This does not reproduce or establish the cause of the reported persistent native
slowdown; Hyper-V and Windows host tests do not exercise the physical GPU/USB.

Recovery formerly started a complete save as soon as a dirty document met its
periodic deadline, including the first update after releasing a drag. It now
requires a completed preview and five quiet seconds after the last commit.
Inactive dirty tabs advance pending rendering in bounded steps so recovery does
not lose those documents. Native project save now buffers chunk/tile headers and
RLE payload into 16 KiB file writes. The supplied cat recovery writes 12,662,056
bytes in 775 API calls, reloads with a valid CRC and reproduces the same pixels.
CRC validation, short-write handling, temporary replacement and failure cleanup
remain in place. A synchronous USB operation can still exceed a frame budget;
this is not a new asynchronous storage owner/queue.

Rate-limited native diagnostics now separate slow SACX continuation slices from
slow compose frames. The compose line includes wall/scene/paint microseconds,
layer builds/painted pixels/texture uploads since the preceding completed frame,
and the last UI job duration. Dihcasso also logs release state, recovery start/end
and slow updates. These allow the next hardware log to distinguish app work,
recovery I/O, repeated retained repaint and GPU/completion timing without panel
switching experiments. No persistent hardware fix is claimed by the host tests.

Native log follow-up: recovery took 20,913 ms, individual SACX file_write slices
reached 187 ms, and a document render update took 439 ms. A slow compose during
recovery reported wall 56,355 us versus scene 347 us and paint 269 us. Wall-clock
compose includes delays in the main loop and is not a GPU execution measurement.

DIHC now verifies CRC while reading into the transactional candidate, then
commits only after parsing and whole-file CRC succeed. Forward-skipped preview
chunks also pass through the checksum. The native sample reads 12,661,504 bytes
(including the initial four-byte format probe) in 774 calls with zero seeks,
and retains raster hash fad5f5d3a65e956a. This replaces the separate checksum
read plus decode read; corrupt-file and short-read tests still preserve the
active document.

Saving computes the payload checksum during serialization and combines it with
the finalized header checksum using the CRC-32 zero-byte operator over GF(2).
The checksum-combination property is also documented in the official zlib manual:
https://zlib.net/manual.html#Checksum . No zlib dependency or file-format change
is introduced. Native recovery writes 12,662,056 bytes in 774 calls and performs
zero read calls; reloading independently validates the stored CRC. Temporary
replacement and injected-write-failure preservation remain tested.

Recovery checks for renewed mouse/keyboard input or focus before the next write.
It abandons the temporary file and preserves the previous valid snapshot when
interrupted, then retries on its normal schedule. It cannot interrupt a USB
request already executing. This remains cooperative foreground I/O, not an
asynchronous storage-owner queue.

Document work now checks a two-millisecond elapsed-time deadline between strips
of at most four rows/columns. Vector shapes no longer count an entire layer as
one row-budget unit; pixelate/sharpen scratch copies are sliced too. The deadline
is cooperative, so allocations, a slow API call or an individual strip can exceed
it. Tests use an advancing clock and compare exact full-render output, including
translucent vector edges and filter dependencies.

Retained window stacking changes now damage the destination rectangle even if
position, dimensions and cached content are unchanged. The ARM64 renderer test
raises a retained layer and requires composition damage without rerasterization.
Dihcasso has a small footer progress bar for project reading, preview rendering
and export stages, with hide/cleanup checks on success, cancellation and failure.
