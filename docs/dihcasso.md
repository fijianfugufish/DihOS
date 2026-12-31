# Dihcasso

Dihcasso replaces Image Editor with a viewer-first workspace. Ordinary images
open in View; native projects and screenshot captures open in Edit. Done keeps
the edited composite in its tab. The source image is never implicitly saved over.

## Using the workspace

- View: drag to pan, wheel or +/- to zoom, F to fit, 1 for actual size, and
  Left/Right to browse the containing folder. The overflow menu contains
  filmstrip, slideshow, image information, and fullscreen (F11).
- Edit: use the tool rail and contextual fields. The right side has Layers,
  Colour, Properties, and Undo pages. Tab temporarily hides the panels.
- Toolbar width and opacity are remembered per drawing tool for subsequent
  strokes during the session. Properties changes affect only the selected
  object and do not replace those tool defaults. New vector marks use the
  current drawing colour.
- Brush B, eraser E, eyedropper I, rectangular selection M, magic wand W.
  Space-drag pans while editing. Shift constrains crop, resizing, and strokes.
  Ctrl-drag moves on an eight-pixel grid and snaps to canvas-centre guides.
- Lasso closes when released; polygon selection finishes with Enter. Shift
  adds to selections, Ctrl subtracts, and Shift+Ctrl intersects rectangular
  and elliptical selections. Selection edges appear on the canvas.
- Selection outlines trace the displayed mask, including holes, concave edges,
  and separate islands. Outlines stay one screen pixel wide when zooming and
  are drawn over the cached photo without resampling it after mask-only changes.
- Rectangle, ellipse, lasso, polygon and gradient gestures show live canvas
  guides before they commit. Polygon selection follows the pointer between clicks.
- Selections constrain painting and newly created images, vector marks, text,
  and filters. Use Deselect in the toolbar, Ctrl+D, or Escape to clear the active
  boundary. Completed elements stay editable, with a permanent cut boundary that
  moves and scales with the element. Later edits change the same element without
  retaining a separate outside copy. The blue box and resize handles fit the
  visible pixels, including cut strokes. Canvas resizing affects the document.
- Properties follows the selected element: pen width/softness, blur radius,
  pixel size, exposure, levels, curve points, and other relevant values. Colour
  has its own page. The panel scrolls with the wheel or its scrollbar.
- The workspace measures the system font, uses fractional text sizes for compact
  controls, fits long labels, and wraps dialog and information text. Scroll the
  right panel to reach controls that do not fit at smaller window sizes.
- Clone and healing use Alt-click to establish a source. Mask painting uses
  white to reveal and black to hide. Paint edits respect selections and masks.
- Locked layers (including children of locked groups) ignore canvas clicks.
  Select them from Layers to inspect or unlock them. Move/resize outlines follow
  the pointer immediately while filter previews update.
- Each gradient creates a separate raster layer; existing image pixels remain
  unchanged. Drag from foreground to background colour for a linear gradient.
  Hold Shift through mouse release for radial: the start point is the centre,
  and the drag length sets the radius. Active selections become transparent
  coverage on the new gradient layer. One undo removes the whole gradient.
- Colour offers HSV, ARGB hex input, background colour, recent colours, and
  five saved swatches. Ctrl-click a saved swatch to replace it.
- Filter adjustments have Preview, Apply, and Cancel. They remain editable
  layers; choose the same adjustment again to edit its parameters.
  The Move tool selects blur, pixelate, and adjustment regions on the canvas.
  Drag to reposition them or use the blue corner handles to resize them. Moving
  a filter changes which pixels it affects, leaving the underlying image in place.
  Numeric filter parameters accept the full signed 32-bit range, including
  negative amounts and reversed levels. Sliders offer convenient working ranges
  without limiting typed values. Pixel sizes are nonnegative; zero disables blur
  or pixelation. Huge blur radii use the image extent as their effective radius.
- Text supports eight editable lines, bundled Sans/Serif/Mono faces, alignment,
  and sizes from 6 to 256 pixels. Shapes support separate fill and stroke colour.
- Colour has explicit Drawing, Stroke, and Fill targets. Stroke edits the
  selected pen/shape/text colour; Fill colours and fills a selected rectangle or
  ellipse. Drawing changes the colour used by future marks. The picker shows
  saturation/value and hue markers; swatches, recent colours and hex fields use
  the same target. Hue changes preserve the selected colour's alpha.
- Blur, pixelate and redaction show a blue rectangle while dragging. Drawing
  can begin in the canvas surround and continue past the image edge; the canvas
  clips the result without clamping the gesture's endpoints.
- New canvas offers 1080p, 720p, 480p, 360p, square/portrait, and 64/32/16/8 pixel
  presets. The Width x Height field accepts arbitrary dimensions from 1 to 8192.
  Small canvases start with a one-pixel hard brush, no stroke smoothing, nearest
  sampling and the pixel grid enabled. Edit > Pixel pencil also configures a
  one-pixel brush without smoothing; it paints on the selected raster layer.
- Image > Resize image scales the editable canvas and layer geometry, keeping
  raster assets and layer types editable. Canvas size changes the work area
  while retaining layer positions. Export size changes only the output image.
- Filter > More fun filters contains Sepia, Posterize, Threshold, Solarize,
  Rainbow and Vignette. Grayscale is also an editable adjustment layer. Filter
  dialogs retain Preview/Apply/Cancel and their controls remain in Properties.
- Curves takes five output values for input brightness 0, 64, 128, 192 and 255.
  The default 0 64 128 192 255 leaves colours unchanged. Raising the middle
  outputs brightens midtones; lowering them darkens midtones. The mapping applies
  independently to RGB channels and preserves alpha.
- Save (Ctrl+S) writes an editable project. Export (Ctrl+E) selects PNG/JPEG/BMP,
  JPEG quality, and an alpha background. Preparation and flattening yield between
  updates; Escape cancels these stages safely. Image encoding uses the local
  encoder and busy-pumped writer, without submitting remote workers. Large
  exports can keep the busy indicator active until encoding finishes.

Animated GIF and WebP viewing decodes frames sequentially, with play/pause and
frame stepping. Edit captures the displayed frame as a still document. Saving
an animated image as a native project also freezes that frame.

## Documents and safety

Up to eight tabs retain separate documents, histories, view positions, and
recovery state. Folder navigation preserves dirty work in another tab. Every
dirty tab is eligible for a recovery snapshot once per minute, including
inactive tabs. Snapshots live in `0:/Documents/Dihcasso/Recovery`; recovery is
offered at startup. Saving or deliberately discarding a document removes its
snapshot. Recents and palettes live under `0:/Documents`.

DIHC v1 (`.dihc`) uses a versioned, CRC-protected chunk container. It embeds
named layers with stable IDs, pass-through groups, raster data, grayscale masks,
text, vector strokes/shapes, adjustments, transforms, and an optional composite
preview. Raster and mask payloads use independently encoded 32×32 RLE tiles.
Projects containing retained selection clips or stroke softness declare required
feature flag 1. Feature flag 2 declares object-relative cuts, transformed strokes,
and extended filter values. Shared clip assets use compressed grayscale tiles.
Feature flag 4 declares movable adjustment regions. Earlier projects' adjustments
reopen with their original whole-canvas coverage before they are moved or resized.
Feature flag 8 declares the extended creative filter set.
Older readers reject unsupported flags instead of silently changing appearance.
The reader validates sizes, counts, references, group cycles, and required
features before replacing the active document. DIMG v1 remains readable; the UI
upgrades saves to `.dihc`.

Save/export writes to a temporary destination and uses a backup while replacing
an existing file. Failed replacement restores the previous file; interrupted-save
backups are preserved. Export does not clear project dirty state. Redaction always
exports opaque coverage, while the original content stays editable in the project.

Raster and mask undo journals changed 32×32 tiles rather than copying whole
images for every stroke. Repeated brush stamps share stroke opacity, and pending tile lookup is indexed.
History is bounded to 100 entries and a 32 MiB pixel
journal per document. A reusable allocator pools small objects within a 96 MiB
application heap budget, respecting SACX's sixteen allocation-slot limit.
Images retain the kernel's 256 MiB aggregate pixel budget. Scratch buffers are
allocated only for filters that need them; plain viewing and animation avoid a
full layer-render pass.

The viewport keeps one optional cached image within the kernel image budget.
Selection guides reuse that image, and panning copies its overlap and samples
only exposed strips. If the extra cache cannot be allocated, rendering falls
back without changing the output. Idle updates do not repaint or reset the
window title. Text labels own persistent display buffers because SACX retains
their pointers. Fractional PSF text scaling uses area coverage to preserve
thin strokes; integer-size text keeps the original sharp bitmap path.

Live pen/shape edits and unrotated layer transforms now recompose only the union
of their affected pixels. The viewport patches the corresponding cached region
instead of resampling the whole image. Unchanged drag positions do no render
work, and interactive updates use a bounded compositor step instead of waiting
for a full-image render inside the mouse callback. Finishing a gesture commits
its current preview without doing another full render. Full rendering remains
the verification reference and the path for document-wide changes, text and
rotated transforms.
Blur, pixelate and sharpen expand damage through their input dependencies;
filters away from an edit are skipped. Whole-canvas effects still require
whole-canvas processing. Host checks compare partial renders against that
reference for translucent strokes, selection cuts, and every blend mode.

## Building and checking on ARM

```powershell
.\tools\test_dihcasso.ps1 -BuildApp
.\build.ps1 -ProjectRoot . -ArmOnly -KernelOnly `
  -KernelAa64Out build/dihcasso-kernel-aa64.elf
```

The test script runs document/undo/native-format/animation tests, UI and tab
lifecycle tests, production PNG/JPEG/BMP encoder round trips, and shared API
layout checks. UI tests enforce widget budgets and generate geometry snapshots
under `build/dihcasso-ui`. They check 800×600 and 1120×720 layouts, background
recovery, dirty navigation, and modal actions.
The export integration suite runs the complete application state machine against
the production encoders and real files, decodes all three outputs, and exercises
permanently running/unavailable workers, cancellation, write/replacement failures,
large images, alpha, and retry. Textbox mocks return character counts like the
native API; canvas tests include `16x16`, spaced/uppercase forms and UTF-8 `×`.

Layout checks read the packaged 29-pixel Solarize font and its glyph widths.
They check control intersections, text bounds, fields, every panel (including
scrolled content), menus and dialogs at 800×600, 1120×720 and 1920×1080.
`python tools/render_dihcasso_ui.py` renders the snapshots with that font and
the actual RGBA glyph assets for host visual review; these are not guest screenshots.
Production dropdown tests cover moved/resized anchors, label centring, lower-edge
popup placement and closing hidden controls. Icons use a shared artboard and
supersampled round strokes rather than biased square pixel stamps.
The UI harness retains text pointers like the production renderer, checks label
lifetimes, and compares cached pans pixel-for-pixel with full redraws. It also
checks idle repaint counts and allocation-failure fallback. Production glyph
tests check thin-stroke retention, fractional edge coverage, and alpha.
Keyboard undo/redo tests keep the mouse stationary and verify that the restored
viewport is published immediately. Deferred or failed image publication never
advances the displayed version, so the next update retries it. Restoring history
also invalidates the viewport cache before publishing the restored composite.
Ctrl+Z during an unfinished gesture cancels that gesture without undoing an
older committed edit or leaving the pointer capture active.
The kernel CPU damage queue now retains pending rectangles across idle and
multiple render calls until Hyper-V consumes them. Previously a later render
could clear the notification while the framebuffer already contained the new
pixels, leaving the host display stale until mouse damage covered that area.
Production renderer tests verify the host-visible pixel copy and queue draining,
including partial reads. Tool selection refreshes toolbar values immediately.

UI pressure tests also allocate from the production kernel graphics pool with
860 existing desktop objects and account for native widgets' internal children.
The old shared 1,024-object limit reproduces modal initialization failure; the
updated bounded 4,096-object pool passes the workspace checks under the same
pressure. Startup exit messages now retain the failing control's stage.

Use `build/sacx/dihcasso.sacx` with the matching updated ARM kernel. Dihcasso
requires the expanded bounded widget capacity and append-only fullscreen/export
job controls. Older applications retain their existing API offsets.

The installation path is `/OS/System/Programs/Dihcasso/dihcasso.sacx`. Explorer
and screenshot capture prefer it and fall back to the historical Image Viewer
path. Normal deployment also installs the historical alias and bundled fonts.
No USB or VM deployment is performed by the test script.

To prepare a Hyper-V update while preserving the latest packaged Dihscover:

```powershell
python tools/package_dihcasso.py
python tools/package_dihcasso.py --check
```

The default output is `build/dihcasso-hyperv-20261106`, based on
`build/dihscover-init-fix-20261106`. Use `--output` for a new package name.
The packager verifies every base and output file, includes the matching ARM
kernel and both launcher paths, and preserves unrelated base assets. It does
not mount or update the VM disk. The package is accepted by
`tools/hyperv.ps1 -Action Update -PackagePath build/dihcasso-hyperv-20261106`.

## Current boundaries and remaining roadmap

The implemented editor includes painting, selections, raster masks, common blend
modes, pass-through groups, annotations, typography, adjustments, retouching,
canvas resizing, crop/rotation/flip, and safe project/export workflows. Lasso/polygon paths have live overlays;
Escape rolls back an unfinished brush, mask, shape, or move gesture.

The remaining work from the full vision is an entirely tiled in-memory compositor,
fully asynchronous project I/O, richer metadata,
isolated group compositing, and WebP export. Project I/O currently reads and writes
bounded chunks with cooperative scheduling checkpoints and blocks editing
callbacks until the operation finishes. Nested groups duplicate their children
and masks with independent pixels and remapped stable IDs. Rendering currently retains full
pixel buffers behind incremental row rendering; native storage and pixel history
are tiled. Merge Down accepts adjacent normal paint/annotation layers; effects
and backdrop-dependent blends require Flatten Visible to preserve appearance.

Host checks and an ARM kernel build do not replace on-device verification of
pointer capture, Explorer/screenshot handoffs, actual font/layout rendering, USB
failures, and responsiveness with large multi-layer documents.

## Native project loading and worker scheduling

Native DIHC loading now buffers aligned 16 KiB reads and performs RLE-pair and
chunk-position operations in memory. CRC remains mandatory and uses a table-based
implementation. The loader retains transactional document replacement and yields
at 16 KiB progress checkpoints, including storage refills.

A 12,661,500-byte, 1200×1600 six-layer project measured 1,560,163 file reads and
7,616 seeks before this change, versus 1,545 reads and zero seeks afterward, with
identical raster pixels. Host ARM64 load timings were 223 ms and 143 ms; these
numbers do not establish native USB performance or frame responsiveness. Tests
cover buffer boundaries, short reads, I/O-failure rollback and corrupted files.

The kernel compute queue now shares the oldest queued work across idle remote
cores and synchronizes claim/cancel/reuse/completion. It still excludes core 0.
A native ARM64 thread test covers 10,000 submissions with concurrent producers,
workers and cancellation. This improves compute scheduling; it does not make
blocking filesystem/controller calls into an asynchronous device service.

See [the compute and I/O pipeline plan](parallel-work-pipeline.md) for the current
ownership/locking audit, proposed request/completion queues, implementation order
and native responsiveness acceptance tests.
