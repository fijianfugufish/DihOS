# Phase 13 • Shared controls and SACX integration

## First pass

Regular windows share minimise, fullscreen and close controls. Minimise uses
the existing window state and dock restore path. Modal children and popups
omit minimise. The fullscreen dimensions and font also size minimise, so
existing SACX window styles keep their binary layout.

The legacy SACX `window_visible` query counts minimised windows as open.
Existing clients including Dihscover use false to exit. Use `window_focused`
to gate keyboard input. A future distinct visibility query could let apps
pause expensive drawing while minimised.

Use [sacx_ui_controls.h](../sdk/sacx/include/sacx_ui_controls.h) with a
resolved theme. `sacx_ui_button_fill` selects a background from button state.
`sacx_ui_ink` preserves a preferred label colour at 4.5:1 contrast or selects
black or white. Supply the final opaque RGB background, including any tint.
The kernel binds title-bar glyphs to the animated button fill. This is opt-in
for other controls and leaves artwork and document colours alone.

## Application direction

- Keep File Explorer built in. SACX file handles already use KFile directly.
  Open and Save dialogs still use the Explorer dialog entry points. Separate
  the picker interface from the browser window before changing that boundary.
- Refine Settings incrementally using shared controls. Keep navigation
  captions short and go straight to controls on detail pages.
- Plan a standalone SACX Text Editor after the shared controls are ready.
  Packaging and process isolation are separate milestones. See the
  [userspace bridge](dihscover-sacx-userspace.md).

## Native USB checks

Try light and dark button fills, hover, press and release on focused and
inactive windows. Resize and snap, then minimise and restore from the dock
and Alt+Tab. Check that fullscreen hover still opens snap choices. Repeat
with a SACX app and verify that its state survives. Check an Open dialog
and its blocked parent, then cancel and confirm normal minimise returns.

## Phase 13.1 • Settings controls and scrolling

- Visual effects uses switches for corners, shadows, reduced motion and
  glass. Sliders update the number while dragging and preview on release.
  The numeric fields still allow exact values. Opacity follows the current
  blur mode. Blur itself keeps its existing immediate save behaviour.
- Mouse & scrolling accepts 25–500% pointer speed. Blank uses 100%.
  The driver and saved profile validation both accept 500%. Reverse
  scrolling and the 12-hour clock use checkboxes.
- Dock offers inline choices for edge, size, display mode and alignment.
  Navigate with arrows, Home or End. Enter or Space selects. Esc dismisses
  the list before cancelling a preview. Grouping and auto-hide are separate.
- The launcher and Settings lists use a clipped extra row for wheel
  transitions. Reduced motion and thumb dragging bypass animation.
  File Explorer keeps its existing scroll behaviour.

[Shared SACX helpers](../sdk/sacx/include/sacx_ui_controls.h) provide range
mapping, option navigation and wheel pacing without changing the runtime ABI.
Kernel [controls](../kernel/include/kwrappers/kui_controls.hpp) provide the
retained drawing objects. SACX clients supply their own drawing and input.

### Native checks

Try 500%, then Esc to restore the previous speed. Verify that 501 is
rejected. Check an exact numeric edit followed by a slider drag and Keep.
Reboot to check persistence. Open the dock edge list, cancel, then try a
different edge and Revert. Scroll quickly in both directions in Apps and
Settings, click a moving row and repeat with reduced motion enabled.

## Phase 13.2 • Pixel scrolling and Settings navigation

The launcher and Settings lists keep a pixel offset and a destination.
Each wheel detent contributes 28 logical pixels. Rapid inputs accumulate,
reversal cancels remaining travel, and pressing a row stops motion at the
current pixel. The scrollbar follows partial rows and supports direct
dragging. Reduced motion applies the same pixel distance immediately.
The SDK exposes this calculation as `sacx_ui_pan_step`. Existing clients of
the whole-row helper and File Explorer retain their previous behaviour.

Settings keeps up to 24 visits while the window is open. Use the header
arrows or Alt+Left and Alt+Right. Search text, selection and scroll position
are restored when returning to a list. A new destination after Back clears
the forward history. Closing and reopening Settings starts a fresh history.

Dimensions has six sliders. Blank numeric fields inherit defaults.
In a slider's numeric field use Up or Down to adjust by one, or hold Shift
for ten. Wallpaper fit, slideshow timing and app accent have choice lists.
High contrast and per-app theme enforcement use switches.

### Native checks

1. Wheel slowly, then rapidly, and reverse direction in the launcher and
   Settings apps list. Check a partial row, then drag the scrollbar.
2. Search Settings, open a result and return with Alt+Left. Check the query
   and position. Use Alt+Right and try a different destination after Back.
3. Preview a dock height and restore it. Test the numeric keys and Keep
   focus outline. Verify wallpaper fit, slideshow and a single app override.

## Phase 13.3 • Full-screen Win+X

Win+X opens Power and accounts on an opaque theme background. It uses
the same exclusive session loop as profile management. Normal desktop
updates pause until the session screen closes. Quick Settings retains
its anchored popup. No new account or lock requirement is involved.

Use the displayed shortcuts, Tab, Shift+Tab or the arrow keys. Esc,
Cancel or another Win+X returns to the desktop. Power confirmations
start on Cancel and retain the 500 ms guard. Left returns to the menu.

On hardware, open Win+X with overlapping windows, check that the dock,
desktop and HUD are covered and verify pointer movement. Open a restart
confirmation, use Left and then Esc. Check that focus and window order
are restored without triggering an action. Test the anchored menu separately.

## Phase 13.4 • Trackpad precision

The launcher and Settings read fractional vertical motion from the
trackpad. Contact reports use 96 units per wheel tick and the relative
gesture recogniser uses six. The input layer supplies a correction to
the legacy tick count so a boundary crossing contributes only the actual
distance moved. Hardware reports containing only whole wheel events
still have their original resolution.

Scrollbar dragging includes the trackpad movement left over before
pointer sensitivity scaling. The thumb stays directly tied to the drag.
Legacy whole-row clients and the visible system pointer keep their
existing input behaviour.

On hardware, try a short two-finger movement over Apps and Settings.
Drag the thumb slowly with pointer speed at 100% and 500%, then reverse
direction. Check that release holds the displayed offset. Repeat with
reverse scrolling and reduced motion enabled.

## Phase 13.5 — Mouse & scrolling

Pointer speed and scroll speed each accept 25–500%. Blank means 100%.
Scroll speed scales fractional gestures and wheel distance in Apps and
Settings. Dragging a thumb, clicking the track and keyboard navigation
keep their previous distances. Legacy row-based lists are unchanged.
Scroll animation can be turned off independently. Reduce motion still
takes priority. Reset mouse settings restores both speeds, normal direction
and the animation preference, leaving the clock and theme alone.

Appearance v14 uses the former reserved preferences word for the scroll
percentage and bit 15 for instant scrolling. Older profiles start at 100%
with animation enabled. Older kernels may reject a saved v14 profile.

On device, compare short two-finger strokes at 25%, 100% and 500% with
pointer speed unchanged. Try reversing direction with animation disabled.
Check Reset and Revert, then Keep and reboot to check persistence.
