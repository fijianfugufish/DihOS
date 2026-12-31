# Phase 14 — Multitasking

## Task view

Win+Tab opens a full-screen overview of the current desktop. Each page
holds six windows, including minimised windows. Cards use retained
thumbnails when available and fall back to the title. Click a card, or
use Tab, Shift+Tab, arrows and Enter. Previous and Next change pages.
Esc or right-click dismisses the view without selecting a window.

Choose a desktop by clicking its name or pressing 1–8. Drag a card onto a
desktop name to move the window and follow it. The window manager keeps
modal children with their owner. N creates a desktop. F2 starts a new name
(18 printable ASCII characters). Enter accepts it, an empty name restores
the number and Esc cancels. Delete merges the current desktop into a
neighbour. The last desktop stays open. Names last for the session.

## Snap Assist and shared resizing

Snap left or right with Win+Arrow, edge dragging or the maximise menu.
If the other half has no snapped partner, choose a compatible window or
press Esc to leave it empty. Drag the inside edge of either half to resize
both windows. Each keeps its minimum width. Outside edges and corners
still resize a single window. A change in work area resets the divider
to the centre. Quarter snaps remain independent.

The first SACX window uses the existing per-profile placement store, keyed
by launch path. It has 16 app slots shared with native windows. Free moves
and resizes are saved after a delay. Snaps and maximised bounds are excluded.

## Three-finger input

Three simultaneous contacts on the native multitouch path enable swipes.
Up opens Task view, down dismisses it or toggles Show Desktop from the
desktop. Left moves to the next desktop and right to the previous one.
The recogniser triggers once until release. Relative-only reports do
not carry enough information to recognise these gestures.

## Native USB checks

1. Open Settings, Terminal and a SACX app. Minimise one. Try Win+Tab,
   then select each window. Check for stray clicks and launcher popups.
2. Create and rename a desktop, drag a window over, then close that
   desktop. Check that the window survives and Alt+Tab still works.
3. Snap two windows, drag their divider to both limits, replace a
   partner and check the gap. Repeat with the dock on a side.
4. Move and resize a floating SACX window. Wait a few seconds and
   relaunch it. Verify its controls still fit.
5. Try each swipe. Check that a two-finger scroll still works after lift.
