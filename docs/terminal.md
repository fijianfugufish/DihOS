# DihOS terminal

The prompt occupies the next row of the ASCII grid after the transcript. Output wraps when the window resizes. Page Up, Page Down, and the mouse wheel move through scrollback. Up and Down recall commands and restore the current draft.

The prompt highlights command names, options, quotes, and operators. A grey suffix shows the available completion. Tab accepts it, Escape dismisses it, and Enter runs the text you typed.

```text
system help
system help files
system help files list
system help syntax
system help developer
files list /OS
files list /OS view=plain
files read "/notes/My file.txt" | text match needle=idea
files go /OS
system echo "Build ready" fg=A1F0DC bg=203A45
```

Tables and `system echo` can use foreground and background colors. `system echo` colors output rows. Copying, pipes, captures, and logs use plain text. Most commands use a group and action. `dite` and `sac` are direct entry points. `system help developer` lists developer tools and test fixtures, including `test run`.

## Apps in the current terminal

- `dite [path]` opens UTF-8 text or starts an untitled document. Use Ctrl+S to save, Ctrl+F to find, and Ctrl+Q to quit. Shift+Delete removes the word at the caret. A dirty buffer offers save, discard, or cancel. Dite preserves existing line endings, limits documents to 256 KiB, and displays the backup path if save recovery is needed.
- `files browse [path]` starts in the current directory by default. Use arrows to select, Enter to open a folder or preview a file, E to edit, Backspace to go up, and Escape to return. Quitting Dite restores the browser selection.
- `system monitor` refreshes task states, memory, and uptime once a second. Use the arrows to scroll and Escape to return.
- `system run <app.sacx> terminal=here` hosts a compatible SACX app in the current terminal. You can pass one optional file path after the app path. Start terminal apps from standalone shell commands.

## SAC prompt

Type `sac` to enter `sac>`. Use `run <path.sac> [args...]` for files, `status` for the last result, `help` for commands, and `quit` to return to DihOS. Enter a SAC statement to run it. Interactive variables persist until you quit. Ctrl+Enter expands the current prompt into a numbered draft with `sac>` before line 1. Enter adds a line and Ctrl+Enter runs the draft. Escape collapses the draft. Press Ctrl+Enter from an empty prompt to recover it. The `:begin`, `:submit`, and `:cancel` commands also support multiline snippets. Ctrl+C stops an active run. Quote paths or arguments containing spaces. Use `input reply "Your answer? "` to wait for a reply and store it in `$reply`.

Use Shift with the arrows to select text and Ctrl+Shift with Left or Right to select by word. Ctrl+A selects the draft, and Ctrl+C, Ctrl+X, and Ctrl+V use the system clipboard. Pasting several lines at the SAC prompt opens the inline draft with the pasted text ready to edit.

Tab accepts the grey suggestion or advances to the next four-column stop. With a selection it indents the selected lines. Shift+Tab removes an indent, and Ctrl+Space accepts a suggestion without indenting. Enter carries the indentation forward and inserts an `end` for a new block at the bottom of the draft. Quotes and brackets can insert a matching closer as you type.

Ctrl+R shows saved multiline entries as their first line followed by `...`. Search includes the whole script. Enter restores it to the inline draft for editing.

Submitted commands keep their syntax colors in scrollback, including the source line numbers of an expanded SAC draft. SAC scripts run in short slices so you can keep using the desktop and other terminals while one runs. Ctrl+C stops the active script in the SAC prompt. The SAC instruction limit still applies.

## Data and jobs prompts

Type `data` for the `data>` prompt. Use `load /OS` to load directory rows, `where kind=file` to keep files, `sort by=bytes order=desc` to put the largest first, and `take count=10` to keep ten rows. `show` redisplays the current rows. Load the directory again to start over. The set holds up to 512 rows.

The same operations work in a single shell pipeline:

```text
files list /OS | rows where kind=file | rows sort by=bytes order=desc | rows take count=10
files list /OS | rows where name=.sac | rows names | text count
```

Type `jobs` for the `jobs>` prompt. Use `copy "/source file" "/new destination"` to start a background copy, `list` to get the ID, and `watch 1` to see updates. `unwatch` stops reporting, `cancel 1` stops the copy, and `clear` removes finished entries from the list. The copy requires a new destination and publishes it after the transfer succeeds. System Monitor shows each job's state and progress.

Subshells open directly at their prompt. Type `help` to see that mode’s commands or `quit` to return to the main shell. Background copies continue after you leave the jobs prompt.

## Reuse terminal output

A table header stays at the top of the viewport while its rows scroll past. Shift+Delete removes the word at the caret in the shell and SAC prompt. On whitespace it removes the next word.

Use `^` for the last result, `^2` for the previous result before that, and `^^` to search retained output in this terminal. References ignore echoed commands. The shell keeps table columns when you filter with `text match` or project with `rows select`. Use `rows csv` to export a single schema or `rows names` to turn the Name column into text. The `>` operator creates a new output file and `>>` appends. Quote paths that contain spaces.

```text
files list /OS
^ text match match=.sac | rows select columns=name,bytes
^ rows csv > "/script inventory.csv"
^^ text match match=ready | text page
files hash "/script inventory.csv"
files compare /before.txt /after.txt
```

Use `text page` with a path or input from a pipe or output reference. The pager accepts up to 2 MiB. Use arrows or Page Up and Page Down to scroll, `/` to search, `n` and `N` to move between matches, and Escape to close. `files compare` returns 0 when the files match and 1 when they differ.

## Search pickers

Press Ctrl+R in the shell to search command history. Use `files pick [path]` to search files in a folder and open one in Dite. Type to filter, use the arrows to select, and press Enter to choose or Escape to go back. A history choice fills the command line for editing. The SAC, data, and jobs prompts each keep their own history. Use Up and Down to recall commands or Ctrl+R to search. Tab accepts the grey completion for the active prompt.

## SACX full-screen text apps

Check `SACX_API_HAS(api, terminal)` before calling the terminal API. A visible app terminal can enter the grid with `SACX_TERMINAL_ENTER`. Query the dimensions with `SACX_TERMINAL_SIZE`, clear the grid, draw ASCII cells with foreground and background colors, and use `SACX_TERMINAL_PRESENT` to display the result.

Call `SACX_TERMINAL_POLL` from an update callback until it returns zero. It returns one event at a time. Key events carry a USB HID usage, modifiers, and ASCII text when available. On resize, query the dimensions and redraw. On overflow, discard any application-maintained held-key state. Call `SACX_TERMINAL_LEAVE` to return to the transcript. Task exit and cancellation also release the grid.

Each cell has its own foreground and background color.
