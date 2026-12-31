# Phase 9 desktop search and clipboard

## Win+Space

Open search with an empty query to see recent items, apps and Settings.
Try `dock`, a file name and `(12+3)*4`. Enter opens the selected item or
copies the calculated result. Ctrl+V appends printable ASCII to the query.
Use arrows, Page Up, Page Down or the wheel to navigate. Escape closes search.

Queries are limited to 39 characters. Arithmetic accepts digits, spaces,
decimal points, parentheses and the operators `+ - * / % ^`. The shell
checks this character set before calling the SAC expression parser.

File search starts after 180 ms of idle typing. It matches names under
`0:/Desktop` and `0:/Documents` in batches of at most ten directory reads
per update. It keeps at most seven directory levels open, including the root.
Paths must fit in 256 bytes with their terminator. The combined list holds
128 results. Refine the query if the list fills. Changing the query or
closing search releases the open directories. No disk index is created.

## Win+V

Copy several different strings, then open history and type to filter.
Enter or a click makes the selected text current for Ctrl+V. Shift+Enter
also attempts a direct paste into a focused native text box or Notes.
Other apps can use Ctrl+V. Delete removes the selected entry and Ctrl+Delete
clears all entries, including those hidden by the filter.

History stores up to twelve distinct text entries in RAM, each up to 16,383
bytes. Copying an existing entry moves it to the front. Reboot clears
history. Clearing history does not remove copies already pasted into apps.

## Win+N and dock badges

Alerts keeps twenty entries in RAM, up to five per app. The dock shows
the total unread count and individual counts on visible app buttons.
Opening the centre preserves unread status. Use Mark all read to keep the
history without badges. Click a row or press Enter to consume its action.
Delete or x dismisses one entry. Ctrl+Delete or Clear all removes the list.
Use arrows and Page Up or Page Down to move between rows and pages.

Save a new file in Notes and move an existing desktop document into a folder
or the Recycle Bin. Check both counts. Each notification should open the
corresponding destination in Files. Desktop launcher errors offer a retry.

### SACX

The optional API field is appended to the v1 table. Check availability
before calling it from a foreground task.

```c
if (SACX_API_HAS(api, notify))
    api->notify("Export complete");
```

The call returns zero on acceptance and -1 on rejection. The runtime
supplies the package identity and task ID. The centre copies up to 79
message bytes and shortens long labels to the available width. Selecting
the alert tries to focus the original task. A closed task stays closed.

## Drag a file into Notes

Drag a single supported text file from Files or the desktop into the
editing area of an open Notes window. Blue indicates a target. Amber
means save the existing edits first. Escape cancels the drag. The source
file stays in place. The accepted extensions are listed in
`kernel/apps/desktop_drop.h`. SAC scripts open as text. Packages, images,
directories and Recycle Bin contents are excluded.

## Native checks still needed

Verify keyboard focus and paste targets with multiple windows, open an
actual nested file on USB, check the calculation above gives 60, and
cancel a running search. Confirm both histories are empty on a cold boot.
Check notification actions with a running and a closed SACX task. Check
the dock in compact mode. Try two Notes windows, unsaved edits, dropping
outside the editor and cancelling mid-drag. General app drop targets remain open.

## Shared controls

Files and Notes are slated for replacement. Keep desktop behaviour independent
of those apps. Their current integrations are examples for the next designs.

- `kwrappers/kui_list.hpp` provides a fixed-row scrollbar for the launcher,
  search, clipboard, window list, Settings lists, Files and the file picker.
  Create it once under the row parent. Pass the local bounds, total rows,
  visible capacity and first row to layout. Use the returned content width
  for row buttons. Pass the parent's screen origin to update. Repaint when
  the first row changes and reset pointer capture when hiding the view.
- `kwrappers/kui_dialog.hpp` shares focus, keyboard actions and button
  highlighting. The caller supplies the widgets and handles the result.
  Tab and Shift+Tab cycle. Arrows move between buttons. Escape cancels.
  Enter activates the focused control. Destructive actions start on Cancel.
  Files and Task Manager use this controller. The Save As picker now asks
  before replacing an existing file. Ordinary Save is unchanged.

On hardware, drag the thumb past the list edges, resize, then switch from a
long search to a short one. Check that scrolling a covered window has no
effect. In a Save As picker use a disposable file, select the same name,
press Enter on Cancel and check that the original contents remain intact.
Tab moves between the path, list and optional filename. Ctrl+L focuses the
path. The list accepts arrows, Home, End, Page Up, Page Down and Enter.
