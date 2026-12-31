# Phase 8 desktop and dock

Phase 8.1 opens Recycle Bin in Files. Win+D shows the desktop.
Win+E opens its folder in Files. All virtual desktops share these icons.

## One boot test

1. Right-click empty space. Create a folder and a text file. Rename one
   through the item menu. Double-click the note, type and save it. Files
   handles folders and dispatches images and SAC programs. Save any open
   editor changes before opening a different document.
2. Ctrl-click icons or drag a selection rectangle in either direction.
   Drag the group into empty space. An occupied or out-of-bounds destination
   should leave all positions unchanged. Drop a test document on a folder
   and inspect the folder in Files.
3. Drag a second test note onto Recycle Bin. Double-click the bin to open
   Files, select the note and click Restore. A duplicate name should leave
   the binned item intact. Delete requires confirmation and cannot remove
   nonempty directories. Leave the bin open, drop another test file on
   the desktop bin icon and check the list refreshes.
4. Open App shortcuts from the desktop menu. Add an application and launch
   it. Remove the shortcut and verify the app still opens from Apps. Shortcut
   removal changes only the icon list. It bypasses the bin.
5. Change icon spacing and arrangement in Settings > Personalisation.
   Align icons resets manual placement. Move a few icons again.
6. Hover over a running dock entry. Expect a thumbnail when the retained
   window surface is available and a title otherwise. Right-click to pin,
   unpin, minimise, show or toggle always-on-top as applicable. Drag one
   pinned app onto another to reorder them.
7. Reboot to check saved icon positions, shortcuts, file contents and pins.

## Storage and artwork

The shell creates `0:/Desktop` on writable storage. Recycling uses a rename
into `0:/Recycle Bin`, created on demand. It covers desktop operations only.
Deletion elsewhere in Files still follows its existing behaviour.
Use Refresh after changes from other tools.

Layout and shortcut keys are stored in alternating checksummed files
`0:/OS/System/icons-a.cfg` and `icons-b.cfg`. The grid shows up to 48 items,
including up to 24 shortcuts and the bin, subject to work area. Additional
files remain available in Files. Positions use app keys or filename hashes.
Renaming a file can give it a new position. Group file transfers handle
each item independently, so a conflicting name can cause a partial move.

Use uncompressed 24-bit or 32-bit BMPs with magenta for transparency.
`0:/OS/System/Images/Desktop/` holds 32×32 artwork for
`bin.bmp`, `folder.bmp`, `file.bmp` and apps named `terminal.bmp`,
`file_explorer.bmp`, `text_editor.bmp`, `task_manager.bmp`, `settings.bmp`
or the package stem plus `.bmp`. Packaged apps can also supply `icon.bmp`
beside the SACX file. The dock and app lists prefer 16×16 variants in
`Images/Taskbar/` such as `terminal16.bmp`. Legacy unsuffixed taskbar
files and `Images/Apps/` still work. A single version serves both sizes.
Missing artwork leaves a text fallback.
See the [16 by 16 UI icon checklist](ui-icons.md) for controls and menus.

## Phase 8.2

Auto-hide dock and Slideshow default to off. Appearance v11 stores both
options in the previous reserved byte. Use Keep within the 15-second preview
to save a change. Older profiles start with both options off.

- Under Dock, enable Auto-hide dock. Maximise or snap a window and check that
  it uses the full screen. Touch the chosen edge with the pointer to reveal
  the dock. Move away for 750 ms to hide it. Check all four edges, drag
  across the hidden edge, and open a dock context menu.
- Choose a wallpaper with other BMP, JPEG or PNG files in the same folder.
  Next wallpaper advances by filename and wraps around. Slideshow offers
  intervals of 1, 5, 15 or 60 minutes. With no image selected, the shell
  looks in `0:/OS/System/Images/Wallpapers/`. A failed decode keeps the
  current image. Automatic changes leave the saved starting image intact.
- Open folders and images in Files and open or save documents in Notes.
  Right-click either dock icon for up to three recent items. Notes filters
  the shared list to documents from Notes. Clear all recent items resets
  the whole list. The last twelve distinct paths are kept in RAM and also
  appear in [desktop search](desktop-phase9.md).

## Remaining work

Native interaction, GPU presentation, persistent USB writes and reboot
recovery require hardware testing. Shared SACX menus and cross-app
drag-and-drop beyond the [Notes target](desktop-phase9.md) remain open.
The native popup transparency issue is unchanged.
