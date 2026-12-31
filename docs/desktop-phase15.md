# Phase 15 — Shared desktop controls

## Desktop brightness

Press F5 to dim or F6 to brighten in five percentage point steps from
10% to 100%. The desktop starts at 100% on boot. This shades the desktop
in software and leaves panel power unchanged. Shift+F5 refreshes Files
or the desktop. Shift+F6 retains Terminal draft folding.

## Find and Windows icons

Find shows icons beside app, file, folder and Settings page names.
Only results without artwork use a text prefix. The Windows tab
uses the same app keys as the dock, including the owner of a modal dialog.
Unrecognised windows use the small generic window icon. Test with Files,
Terminal and a minimised app, then filter the list and switch tabs to
check that the icons stay paired with their titles.

Find shows the [small file and folder icons](ui-icons.md) for recent
items and search matches. Apps use their own artwork first. To test,
scroll between files, folders and apps, then clear the search and check
that long names keep their icons and calculator rows have no leftover image.

## First pass

Profiles & power and its confirmations use the same work area and edge
as Quick Settings. Win+X still opens the full-screen session view.
The dock stays visible while a dock menu or its power confirmation is open.
Power confirmations keep the unsaved-changes warning on screen.

Icon-only buttons use the available square up to 48 design pixels.
They sacrifice padding before shrinking below the 32-pixel row target.
Whole 16-pixel multiples use nearest-neighbour sampling. Fractional fits
use the existing sharp filter. Missing icons retain the text fallback.

Desktop and dock context menus display shortcut hints in a separate
right-hand column where space permits. Type a prefix to highlight a
matching row, repeat an initial to cycle, and press Enter to activate.
After 800 ms the next character starts a new search. Esc or Left returns
from View, App shortcuts and Startup apps to the originating row.
Power shortcuts remain separate from type-ahead.

Dock buttons with hidden labels and idle pinned apps now have delayed
text tips. Running apps retain the preview with a title fallback.
Both use the configured tooltip delay and current theme.

## Reuse

[SACX header helpers](../sdk/sacx/include/sacx_ui_controls.h) provide
menu prefix matching, hover timing and progress width calculations.
These are source helpers and add no runtime ABI requirements.
[KuiProgress](../kernel/include/kwrappers/kui_controls.hpp) uses a
track and fill for Settings memory, storage and preview time remaining.
A zero total hides both shapes.

## Native checks

1. Compare Apps, Windows, Controls and Alerts with pinned app icons.
   Hover them with two different tooltip delays. Check Names only mode.
2. Open Controls, then Profiles & power. Check the shared edge, open
   Restart and cancel. Repeat with auto-hide and a side dock.
3. Right-click the desktop, type V, press Right, then Esc. Check that
   View is highlighted again. Check Shift+F5 on the parent menu.
4. Preview a pointer speed change. Check the countdown bar, Keep and
   Revert. Check RAM and storage on Settings Home.

## Phase 15.1 — Tabs and history controls

Apps, Windows, Search and Clipboard share one tab strip. Click a tab,
press Left or Right, or use Tab and Shift+Tab. Changing tabs resets the
filter and selection and leaves the panel in place. Open with keeps its
file-specific heading and default-app control.

Win+N offers All, Unread and Read. Each row has a read-state button.
Space changes the selected notification's read state without opening it.
Enter opens it and Delete dismisses it. Newer and Older page through the
current filter. Mark all read and Clear all apply to the entire history.

In Clipboard and Notifications, Clear all or Ctrl+Delete opens a footer
confirmation. Enter initially cancels. Tab or an arrow changes the
selection. Esc dismisses the confirmation and leaves the panel open.
A change to the history invalidates a pending confirmation.

The shell shares DesktopTabs and DesktopConfirm in desktop_shell_controls.inc.
The SACX controls header provides tab spacing. KuiConfirmation in
kui_dialog.hpp provides the keyboard focus and revision check.

### Native checks

1. Switch between all launcher tabs with the pointer and keyboard. Try
   a query in each, then open a file with Open with.
2. Generate several notifications. Mark one read, find it on Read and
   move it back with Space. Check that badges follow the unread count.
3. Try Clear all and Esc in each panel. Check that a new notification
   cancels pending clearance. Test confirmation only with disposable data.

## Phase 15.2 — File pickers and drag and drop

The [picker interface](../kernel/include/apps/file_picker.h) is shared
by Settings, the launcher and the SACX runtime. Files still provides
the picker window. Existing SACX Open and Save callbacks use the same
ABI and accept all file types. The older Explorer entry points remain
available for built-in callers.

The launcher shows SACX packages, theme dialogs show .dihostheme files,
and the wallpaper picker shows BMP, PNG and JPEG files. All folders
remain navigable. The picker uses one incremental directory scan to
select a suggested filename. Esc cancels even during a scan.

Drag one item from the desktop or Files onto an open picker. A folder
changes the directory. A file selects it in Open or fills the filename
in Save As. The drop itself never submits the dialog. Save As retains
the existing overwrite confirmation.

Drop a supported image onto Settings → Wallpaper & style, or a
.dihostheme onto Settings → Profiles, to start a 15-second preview.
Keep saves it. Revert or timeout restores the prior configuration.
Finish an active preview before dropping another. Notes retains its
text-only drop path.

## Phase 15.3 — SACX window drops

Drag a file from the desktop or Files into Dihcasso's window to open
it in the tab workspace. Accepted extensions are BMP, PNG, JPG, JPEG,
GIF, WebP, DIHC and DIMG. Dihcasso waits until it has focus and finishes
its active interaction before reading the next drop.

SACX apps can check both functions with `SACX_API_HAS` and call
`window_drop_configure(window, SACX_DROP_FILE, "png,bmp")` on the UI
thread. Combine with `SACX_DROP_FOLDER` to accept directories. An empty
or null list accepts all file extensions. A successful configuration
clears pending drops. Zero flags disable the target.

Poll with `window_drop_poll(window, path, sizeof path)` using a
`char path[SACX_DROP_PATH_CAP]` buffer. Positive results identify a
file or folder with a raw `0:/` path. Zero means empty, -1 means error
and -2 leaves the path queued for a larger buffer. Each window holds
four pending paths in order. A full queue rejects further drops.

### Native checks

1. Open Add SACX app. Drag a package from the desktop, confirm the
   selection, then cancel. Check that focus returns to the launcher.
2. In a SACX Save As dialog, drop a folder, then an existing file.
   Check the name, choose Save, cancel replacement and verify the
   original file is unchanged.
3. Drop an image from Files onto Wallpaper & style. Revert it. Try a
   theme in Profiles, then allow the preview to time out.
4. Cancel a picker during a large directory scan, then immediately
   reopen it. Check ordinary file browsing and text drops into Notes.
5. Leave an unsaved drawing in Dihcasso. Drop a PNG from Files and
   a project from the desktop. Return to the drawing and check its edits.
6. Try a folder, a text file and a drop on the title bar. None should
   open a tab. Check that a covering window blocks drops to the canvas.
