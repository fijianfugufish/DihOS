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

## A first session

1. Enter `system help` for command groups, `system help files` for file commands, and `system help files move` for one command. `system help syntax` explains the operators.
2. Make a practice folder and write a note. Run each line separately. `files here` shows where relative paths start.

```text
files make-folder /Documents/TerminalPractice parents=yes
files go /Documents/TerminalPractice
files write notes.txt "first draft"
files append notes.txt "next step" newline=yes
files read notes.txt
```

3. Type `files read no` and accept the grey continuation with Tab. Quote a path if it has spaces. Tab also completes directory paths, known argument values, and job IDs when the prefix identifies one.
4. Try filtering a directory table from the previous command. `^` means the last output, `^2` the one before it, and `^^` the retained output in this window.

```text
files list /OS
^ text match match=System | rows select columns=name
^ rows csv > "inventory.csv"
```

5. Set a variable directly at the main prompt. Use Ctrl+Enter to open the inline editor for longer blocks.

```text
let name = DihOS
system echo Hello $name
```

## Apps in the current terminal

- `dite [path]` opens UTF-8 text or starts an untitled document. Use Ctrl+S to save, Ctrl+F to find, and Ctrl+Q to quit. Shift+Delete removes the word at the caret. A dirty buffer offers save, discard, or cancel. Dite preserves existing line endings, limits documents to 256 KiB, and displays the backup path if save recovery is needed.
- `files browse [path]` starts in the current directory by default. Use arrows to select, Enter to open a folder or preview a file, E to edit, Backspace to go up, and Escape to return. Quitting Dite restores the browser selection.
- `system monitor` refreshes task states, memory, and uptime once a second. Use the arrows to scroll and Escape to return.
- `system run <app.sacx> terminal=here` hosts a compatible SACX app in the current terminal. You can pass one optional file path after the app path. Start terminal apps from standalone shell commands.

### Editing SAC files in Dite

Open a `.sac` file in Dite for SAC syntax colors and bracket and quote pairing. Tab accepts a completion or inserts spaces to the next four-column stop. Ctrl+Space previews completion and Shift+Tab removes an indent. Enter carries indentation forward, adds a level after a block opener or `else`, and adds a matching `end` for a new block at the end of the file.

Use Shift+Arrow to select text, Ctrl+Shift+Left or Right to select by word, and Ctrl+A to select all. Ctrl+C, Ctrl+X, and Ctrl+V use the DihOS clipboard and support multiple lines. Pasting follows the file's line endings. Ctrl+Z undoes an edit and Ctrl+Y or Ctrl+Shift+Z redoes it.

## Programming at the main prompt

Type `let fruit = apple` and then `system echo $fruit` at the main prompt. The current directory stays in view. Variables are local to one terminal session. Use `sac vars` to list them, `unset fruit` to remove one, or `sac clear` to clear them all. `sac help` shows the programming shortcuts.

Ctrl+Enter opens a numbered inline draft. Enter adds a line, Ctrl+Enter runs the draft, and Escape collapses it while keeping your edits. Press Ctrl+Enter from an empty prompt to recover the draft. Use loops, conditions, and function definitions alongside regular commands inside a draft. Function definitions are available in the draft that defines them.

Use Shift with the arrows to select, Ctrl+Shift with Left or Right to select by word, and Ctrl+A or Ctrl+C/X/V to select all or use the clipboard. Pasting several lines at the main prompt opens the editor automatically. Both editors share command and path completion. Tab accepts the grey suggestion, advances to a four-column stop, or indents selected draft lines. Shift+Tab removes an indent. Enter carries indentation forward. Quotes and brackets can insert a matching closer as you type.

Ctrl+R searches main-prompt history, including the full text of multiline entries. Selecting a multiline entry opens it for editing. Submitted commands keep their syntax colors in scrollback. Scripts run in short slices and can be interrupted with Ctrl+C. The SAC instruction limit still applies.

Run saved scripts with `system run <path.sac> [args...]`. When run on its own at the main prompt, a saved script can prompt for input in that terminal. Use `background=yes` to launch it as a job.

### Libraries and GUI apps

A library file contains top-level `include` and `fn` declarations. For example, save this as `helpers.sac`.

```text
fn double value
    mul value 2
    return $value
end
```

Call it from a draft in the same folder or a script alongside it.

```text
include "./helpers.sac" as helpers
helpers:double 7 -> result
system echo $result
```

Relative paths are based on the file that declares the include, or the current directory for a draft. Imports are scoped to one run. A library can call its own functions with `call` and refer to its own imports by their aliases.

The built-in `gui` library runs in a foreground script or an inline draft. Paste this into a draft, or save it as `example.sac` and run `system run example.sac`.

```text
include gui

gui:window win 120 160 360 180 "SAC example"
gui:label $win 16 16 "Press the button or close the window."
gui:button ok $win 52 16 120 32 "Say hello"

while true
    gui:wait $win -> event
    if "$event" == "close"
        break
    end
    if "$event" == "click:$ok"
        system echo Hello from SAC
    end
end
```

Window and widget coordinates use `top left` order. Widget coordinates start at the top-left of the window's content area. `gui:title $win "New title"` changes the caption and `gui:close $win` closes the window from the script. `gui:wait` pauses until the selected window gets a click or close request. The title-bar X hides the window and returns `close` once. Call `gui:close $win` to release it explicitly, or exit the script to release all its windows. The fullscreen button returns `fullscreen` on entry and `restore` when the window returns to its previous size. `gui:fullscreen $win 1` and `gui:fullscreen $win 0` do the same from SAC. Ctrl+C cancels the script and closes its windows.

#### Controls and drawing

Save a label handle at creation to update it later. The original `gui:label $win ...` form still works.

```text
include gui
gui:window win 100 150 440 310 "SAC form"
gui:label message $win 16 16 "Enter your name"
gui:entry name $win 44 16 220 28
gui:button greet $win 44 252 110 28 "Greet"
gui:radio light $win theme 88 16 105 28 "Light"
gui:radio dark $win theme 88 132 105 28 "Dark"
gui:select $light 1
gui:check emphatic $win 125 16 130 28 "Use caps"
gui:rect swatch $win 172 16 120 42 82DCCC
gui:circle dot $win 172 156 20 E6C484

while true
    gui:wait $win -> event
    if "$event" == "close"
        break
    end
    if "$event" == "click:$greet"
        gui:value $name -> person
        gui:set $message "Hello, $person"
        gui:set $greet "Greet again"
    end
    if "$event" == "submit:$name"
        gui:value $name -> person
        gui:set $message "Hello, $person"
    end
    if "$event" == "select:$dark"
        gui:paint $swatch 263445
    end
    if "$event" == "select:$light"
        gui:paint $swatch 82DCCC
    end
    if "$event" == "change:$emphatic"
        gui:value $emphatic -> checked
        if $checked == 1
            gui:set $greet "GREET"
        else
            gui:set $greet "Greet"
        end
    end
end
```

- `gui:set $handle "text"` updates a label, button, entry, or choice caption. `gui:value $handle -> result` reads text or returns `1` or `0` for a radio button or checkbox. `gui:enable $handle 0|1` disables or enables an interactive control.
- Radio buttons sharing a group name in one window are mutually exclusive. `gui:select $handle 0|1` sets a radio button or checkbox without sending an event. Entries send `submit:ID` when you press Enter. Buttons, radio buttons, and checkboxes send `click:ID`, `select:ID`, and `change:ID` respectively.
- `gui:image picture $win 170 200 96 64 "./logo.png"` loads a BMP, PNG, or JPEG relative to the current directory and scales it to the given width and height. Coordinates for a circle refer to the top-left of its bounding box. Colors are six-digit RGB hex values. `gui:paint` can recolor a label or shape, and `gui:remove` releases any widget or drawing by handle.

#### Styles and screens

```text
gui:define-style base bg=171E2A fg=E1E9F2 border=5979A1 titlebar=25354B
gui:define-style primary bg=2C5363 hover=367080
gui:default-style $win $base
gui:set-style $greet $primary
gui:screen home $win $message $name $greet
gui:screen options $win $light $dark
gui:show $home
```

Use `gui:default-style $base` before creating windows to give each new window and its controls the same palette. The two-handle form `gui:default-style $win $base` applies to one window, including its existing and future controls. `gui:set-style $greet $primary` changes only that control. Apply defaults before per-control styles so the overrides take effect last. A palette applies the colors supported by each target and leaves unspecified properties as they are. For one-off changes, use `gui:style $greet hover 367080`.

Use `bg`, `fg`, `border`, and `titlebar` for windows. Buttons and choices take `bg`, `fg`, `border`, `hover`, and `pressed`. Entries take `bg`, `fg`, `border`, `hover`, and `focus`. Labels take `fg` and shapes take `bg`. A screen lists the widgets to show in its window. Include the same handle in several screens to share a widget. Switching views keeps text, selections, and styles, and hidden controls stop receiving input.

Try `system run /OS/System/Programs/gui_playground.sac` for a two-screen example.

### SAC lists and built-in values

```text
list fruit apple banana orange
system echo $fruit_count
system echo $fruit_2
let i = 2
system echo $fruit_$i
```

List indices start at 1. `$fruit` expands to all items separated by spaces. Use quotes around individual items with spaces when creating a list. Inside a multiline draft, `for item in fruit` iterates through the list. End the loop with `end`. Replace an item with `let fruit_2 = pear`.

`$name` and `${name}` read variables you define. In a saved script, `%0` is the script path and `%1`, `%2`, and so on are the arguments. `%argc%` is the argument count. Names between two percent signs are built-in runtime values. Common examples are `%cwd%` for the current directory, `%status%` for the last status code, `%status_text%` for the last run's status message, `%script_dir%` for the script folder, and `%stdin%` for the script's input.

### Save lists and tables

Use `lists collect` to store one item per input line in the current SAC environment. Collected lists work with `$fruits_count`, `$fruits_1`, and `for item in fruits` just like lists created with `list`. Use `lists show fruits` to emit the items and `lists drop fruits` to remove them.

```text
files read projects/data.txt | text field field=1 delim=space | lists collect fruits
lists show fruits | text frequency
```

Use `tables collect` to keep a whole table, including its column names. A terminal can hold up to 16 named tables. Collecting under an existing name replaces it. Use `tables list` to see saved names and `tables drop inventory` to remove a table. Use CSV redirection to keep a copy on disk.

```text
files list /Documents | tables collect inventory
tables show inventory | rows select columns=name,bytes
tables show inventory | rows values column=name | lists collect filenames
tables show inventory | rows values row=1 | lists collect first_entry
tables show inventory | rows csv > "inventory.csv"
```

`rows values row=1` emits the first data row, one cell per line, in column order. You can also capture a previously displayed table with `^ tables collect inventory`.

## Data and jobs prompts

Type `data` for the `data>` prompt. Use `load /OS` to load directory rows, `where kind=file` to keep files, `sort by=bytes order=desc` to put the largest first, and `take count=10` to keep ten rows. `show` redisplays the current rows. Load the directory again to start over. The set holds up to 512 rows.

The same operations work in a single shell pipeline:

```text
files list /OS | rows where kind=file | rows sort by=bytes order=desc | rows take count=10
files list /OS | rows where name=.sac | rows names | text count
```

Type `jobs` for the `jobs>` prompt. Use `copy "/source file" "/new destination"` to start a background copy, `list` to get the ID, and `watch 1` to see updates. `unwatch` stops reporting, `cancel 1` stops the copy, and `clear` removes finished entries from the list. The copy requires a new destination and publishes it after the transfer succeeds. System Monitor shows each job's state and progress.

Subshells open directly at their prompt. Type `help` to see that mode’s commands or `quit` to return to the main shell. Both prompts accept `lists show`, `lists drop`, `tables list`, `tables show`, and `tables drop`. In `data>`, `tables collect NAME` saves the working table for use back at the main prompt. Background copies continue after you leave the jobs prompt.

### Run a SAC job

In Dite, save the following as `/Documents/TerminalPractice/check-in.sac`.

```text
system echo Waiting for an answer
input reply "What are you working on? "
system echo You entered $reply
```

Run `system run /Documents/TerminalPractice/check-in.sac background=yes`. You can continue typing at the same prompt. Omit `background=yes` to run in the foreground and answer the script in the current terminal.

At the main prompt, enter `jobs`. Type `list` to find the job ID. For job 1, `watch 1` shows new output, `attach 1` gives the next prompt to the script when it is waiting, and `output 1` shows recent output. You can also send a reply with `reply 1 "learning DihOS"`. Use `:detach` to leave an attached input prompt, `cancel 1` to stop a job, and `clear` to remove finished entries. Each SAC job has an independent session and retains its latest 16 KiB of output.

## Protected paths

Shell commands can write, append, copy, move, or remove ordinary files without `unsafe=yes`. The root directory itself and the `/OS` and `/EFI` trees are protected by default. A copy checks its destination. Move and remove also check any protected descendants affected by the operation.

Enter `system protect list` to inspect the rules, `system protect add /Documents/TerminalPractice` to protect that directory, or `system protect remove /Documents/TerminalPractice` to remove its rule. You can also add or remove a rule for an individual file. Changes are saved to the boot drive and reloaded after reboot. An interrupted write leaves the previous valid rule set available. These rules are an interactive shell safeguard. DihOS has no user authentication yet.

Give the override to the file command, as in `files write /OS/protected-note.txt "text" unsafe=yes`, or put it after a redirection path, as in `system echo text > /OS/protected-note.txt unsafe=yes`. Moving or removing `/` itself is blocked.

## Reuse terminal output

A table header stays at the top of the viewport while its rows scroll past. Shift+Delete removes the word at the caret in the shell and multiline editor. On whitespace it removes the next word.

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

### Pick a field from each line

```text
files read projects/data.txt | text field field=1 delim=space
system echo "apple :: 4" | text field field=1 delim=" :: "
```

Fields start at 1. A delimiter is the text between fields. The default is a comma. Use `delim=space` for runs of spaces or tabs, `delim=tab` for a single tab separator, or quote an exact delimiter string. Use `delim=literal:space` to split on the letters in the word `space`. Lines without the requested field are skipped.

### Level 3 practice

From the folder containing `projects`, save this as `projects/data.txt`.

```text
apple 4
banana 2
apple 4
orange 7
banana 3
```

| Task | Command | Result |
| --- | --- | --- |
| Count lines | `files read projects/data.txt \| text count` | 5 lines |
| Keep apple rows | `files read projects/data.txt \| text match match=apple` | Two `apple 4` lines |
| Sort | `files read projects/data.txt \| text sort` | Alphabetical order |
| Remove duplicates | `files read projects/data.txt \| text sort \| text unique` | 4 lines |
| Extract fruit names | `files read projects/data.txt \| text field field=1 delim=space` | One name per line |
| Count each fruit | `files read projects/data.txt \| text field field=1 delim=space \| text frequency` | `apple 2`, `banana 2`, `orange 1` |
| Add the second column | `files read projects/data.txt \| text field field=2 delim=space \| numbers sum` | 20 |
| Average the second column | `files read projects/data.txt \| text field field=2 delim=space \| numbers average` | 4 |
| Save sorted output | `files read projects/data.txt \| text sort > projects/sorted.txt` | New text file |

Use `system help text field` or `system help text frequency` for command arguments and an example. Use `files append notes.txt "Another note" newline=yes` to start an appended entry on a new line when necessary. Performance diagnostics go to the terminal log without appearing in scrollback.

### Work with numbers and variables

```text
let num = 2
numbers sum $num 5 -1
numbers average 2 3
numbers min 2 5 -1
numbers max 2 5 -1
let fruit = apple
files read projects/data.txt | text match match="$fruit"
```

Use `system help numbers` to see the numerical commands. Give them signed whole numbers directly or pipe one number per line. Quotes keep an expanded variable containing spaces together as one argument. A filter such as `text match` still takes its source from a pipe or a retained result. Its `match=` argument can come from a variable.

`numbers count` counts values, `numbers range` gives max minus min, and `numbers median` gives the middle value after sorting. `numbers variance` and `numbers stddev` use the population formula. `numbers summary` shows these descriptive statistics together except for the median. Mean and spread are rounded to three decimal places. Median accepts up to 65,536 values.

```text
list scores 4 2 4 7 3
numbers summary $scores
numbers median $scores
```

### Stream a large file

```text
files read /Documents/big.txt | text match match=ready | text count
files read /Documents/big.txt | text match match=ready | text head lines=20 > ready.txt
```

These file pipelines process 4 KiB chunks. A supported chain can use `text match`, `text head`, and a final `text count`, with optional redirection. Filtering accepts individual lines up to 64 KiB. Counting directly from a file also works with longer lines. Other producers and filters use the existing buffered pipeline. The file pipeline runs in the current command until it finishes.

## Search pickers

Press Ctrl+R in the shell to search command history. Use `files pick [path]` to search files in a folder and open one in Dite. Type to filter, use the arrows to select, and press Enter to choose or Escape to go back. A history choice fills the command line for editing. The main prompt, data, and jobs each keep their own history. Use Up and Down to recall commands or Ctrl+R to search. Tab accepts the grey completion for the active prompt.

## SACX full-screen text apps

Check `SACX_API_HAS(api, terminal)` before calling the terminal API. A visible app terminal can enter the grid with `SACX_TERMINAL_ENTER`. Query the dimensions with `SACX_TERMINAL_SIZE`, clear the grid, draw ASCII cells with foreground and background colors, and use `SACX_TERMINAL_PRESENT` to display the result.

Call `SACX_TERMINAL_POLL` from an update callback until it returns zero. It returns one event at a time. Key events carry a USB HID usage, modifiers, and ASCII text when available. On resize, query the dimensions and redraw. On overflow, discard any application-maintained held-key state. Call `SACX_TERMINAL_LEAVE` to return to the transcript. Task exit and cancellation also release the grid.

Each cell has its own foreground and background color.
