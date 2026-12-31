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

Tables and `system echo` can use foreground and background colors. `system echo` colors output rows. Clipboard text and logs omit colour codes. Table-aware commands preserve columns. Most commands use a group and action. Enter `math`, `data`, `archive`, `jobs`, `network` or `process` alone to open a prompt. `system help developer` lists developer tools and test fixtures, including `test run`.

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
let name = "DihOS"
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

Type `let fruit = "apple"` and then `system echo $fruit` at the main prompt. The current directory stays in view. Variables are local to one terminal session. Use `sac vars` to list them, `unset fruit` to remove one, or `sac clear` to clear them all. `sac help` shows the programming shortcuts.

Ctrl+Enter opens a numbered inline draft. Enter adds a line, Ctrl+Enter runs the draft, and Escape collapses it while keeping your edits. Press Ctrl+Enter from an empty prompt to recover the draft. Use loops, conditions, and function definitions alongside regular commands inside a draft. Function definitions are available in the draft that defines them.

In a draft, Ctrl+Z undoes an edit and Ctrl+Y or Ctrl+Shift+Z redoes it. Undo restores the selection too. Escape keeps this edit history with the draft. Running the draft or recalling a different entry starts a fresh edit history.

In drafts and `.sac` files, end a line with `|` or `|&` and put the next stage directly below it. Enter indents the first continuation by four spaces in both Dite and the draft editor. Further stages keep that indentation. The joined command must fit in 2,047 bytes. This draft displays `21`.

```text
stream range 1 to 6 |
    math sum -> total
system echo $total
```

Use Shift with the arrows to select, Ctrl+Shift with Left or Right to select by word, and Ctrl+A or Ctrl+C/X/V to select all or use the clipboard. Pasting several lines at the main prompt opens the editor automatically. Both editors share command and path completion. Tab accepts the grey suggestion, advances to a four-column stop, or indents selected draft lines. Shift+Tab removes an indent. Enter carries indentation forward. Quotes and brackets can insert a matching closer as you type.

### Keyboard navigation

| Key | Where | Action |
| --- | --- | --- |
| F2 | Main prompt or end of a draft line | Browse built-in commands matching the prefix. The footer shows the selected command's usage. Enter completes the command without running it. |
| F2 | Direct local function call in a draft or Dite | Show the `fn` declaration from this document. In a draft, put the caret at the end of the line. |
| F3 | Idle terminal prompt | Browse the most recent table with rows. Left and Right pan the columns. Enter copies the row as plain text with tabs between recorded cells. |
| Shift+F6 | Draft or Dite `.sac` document | On a block opener, fold through its matching `end`. Shift+F6 again unfolds it. Up and Down skip the folded lines. |

The F2 and F3 lists open in the terminal grid. Type to filter, use Up, Down, Page Up or Page Down to move, and Escape to return. F3 snapshots up to 512 rows. A table without recorded cells uses the displayed lines. The snapshot stays still if a job prints more output.

Each editor can fold one block at a time. Editing or selecting text expands it. Folding leaves the saved and executed text intact. Drafts flag unclosed double quotes and bracket mismatches in common SAC expressions. Dite shows these checks on the status line. The checks run locally as you edit and cover only part of the syntax.

Ctrl+R searches main-prompt history, including the full text of multiline entries. Selecting a multiline entry opens it for editing. Submitted commands keep their syntax colors in scrollback. Scripts run in short slices and can be interrupted with Ctrl+C. Scheduled scripts can keep running until they exit or you cancel them. A synchronous buffered `system run` still stops after 80,000 steps.

Run saved scripts with `system run <path.sac> [args...]`. When run on its own at the main prompt, a saved script can prompt for input in that terminal. Use `background=yes` to launch it as a job.

### Expressions and functions

Use bare variable names in expressions. Quote literal strings. Use `$name` in a command or string, and `${expression}` for interpolation. Replace old `if $x > 0` conditions with `if x > 0` and `return $x` with `return x`. Ordinary commands still accept bare text.

```text
const rate: int = 2
let total = (5 + 3) * rate
total += 1
system echo "Total: $total, next: ${total + 1}"
```

The output is `Total: 17, next: 18`. Types are optional. Choose `int`, `float`, `string`, `bool`, `list` or `dict` to enforce a binding's type. A declaration in a branch or loop is local to that block. To update an outer variable, assign without `let`.

```text
fn scale(x: int, factor: int = 2) -> int
    return x * factor
end

let a = scale(7)
scale 7 3 -> b
system echo $a $b
```

Both forms run in the same draft and print `14 21` together. Calls can nest directly inside arithmetic, arguments, conditions, returns, list transformations and interpolation. Imported functions work the same way, as in `let amount = helpers:double(7) + 1`.

```text
fn scale(x: int, factor: int = 2) -> int
    return x * factor
end

let scores = [4, 2, 4, 7, 3]
let adjusted = scale($(math sum $scores)) + 1
assert adjusted == 41
system echo "Twice again is ${scale(adjusted)}"
```

The script runner can pause inside a call for input or a GUI event. It saves earlier reads and completed calls in a 64 KiB buffer shared by suspended expressions. Call arguments are evaluated left to right. Use a separate statement if the expression exceeds the storage limit. User calls and command substitution are available in running script expressions, including inline drafts. They cannot run in a default parameter, a prompt preview or the calculator.

Script failures stop execution. Use `||` to handle a failed shell command or `try` and `catch` to recover in a block. The optional catch variable is a read-only dictionary with `message`, `status`, `source`, `line`, `function`, `command`, `stack` and `depth` fields. `reason.stack[1]` gives the innermost function when `reason.depth > 0`. The record keeps up to four names, with at most 31 bytes per name. Long text fields are shortened to fit the error record. An uncaught error reports the source line and function call sites.

```text
try
    let denominator = 0
    if denominator == 0
        throw "Missing denominator"
    end
catch reason
    system echo "$reason.source line $reason.line - $reason.message"
end
```

Use `defer` with a shell command to run it when the current function or script exits. Arguments and the working directory are saved immediately. Up to 32 commands can be pending. They run newest first, including when an error leaves the function or the run is cancelled. A caught error inside the same function leaves that function's commands pending. Use commands that can finish without interactive input.

```text
fn greet(name)
    defer system echo "Leaving $name"
    system echo "Welcome $name"
end

greet("Sam")
```

Use `switch` for several possible values. The first matching case runs, with no fallthrough. Put an optional `default` last.

```text
let action = "open"
switch action
case "open"
    system echo Opening
case "close"
    system echo Closing
default
    system echo Unknown action
end
```

### Collections and capture

Lists start at index 1. Access dictionary fields with a dot or a quoted key. Collections currently share the 2 KiB binding limit, including their printable form and type data.

```text
let inventory = [{name: "apple", units: 4}, {name: "banana", units: 2}]
assert inventory[1].name == "apple"
let units = 0
for item in inventory
    units += item.units
end
system echo "Units: $units"
```

Use `filter` to keep items and `map` to transform each one. The parameter lives only inside its braces. Nested transformations share a limit of 1,024 iterations per expression. Returning several comma-separated expressions produces one list.

```text
fn bounds(values: list) -> list
    return min(values), max(values)
end

let scores = [4, 2, 4, 7, 3]
let high = filter(scores, {x => x >= 4})
let squares = map(high, {x => x^2})
let pair = bounds(squares)
system echo "Range from $pair[1] to $pair[2]"
math sum $scores
```

This prints a range from 16 to 49 and a total of 20. An unquoted list like `$scores` supplies one argument per item. Quote it as `"$scores"` to pass its printable form as a single argument. Try the [saved example](../OS/System/Programs/sac2_example.sac) with `system run /OS/System/Programs/sac2_example.sac` on a volume containing the updated programs.

Capture the last stage of a pipeline with `->`. Text filters on plain input yield lists even for zero or one match. A directory table followed by `text match` keeps its columns when captured. Use `files list /Documents view=plain -> names` for a list of names instead. Numeric summaries such as `math sum` yield numbers. Directory tables share the session's `tables` store. Use `tables drop listing` to remove a captured table.

In a SAC expression, `$(...)` captures one shell pipeline as a number, string or list. You can pipe and use `<` inside it. Command chains, output redirection and a second capture target are rejected. For a table, use `-> name` or project it to a list first. A failed substitution stops the assignment and leaves the original binding unchanged.

```text
let fruits = $(files read /projects/data.txt | text field field=1 delim=space)
let total = $(text field field=2 delim=space < /projects/data.txt | math sum)
assert fruits.length == 5 and total == 20
```

```text
files read projects/data.txt | text match match=apple -> matches
files read projects/data.txt | text field field=2 delim=space | math sum -> total
system echo "${matches.length} apple rows, total $total"
files list /Documents -> listing
for entry in listing
    system echo "${entry.name}"
end
```

### Libraries and GUI apps

A library file contains top-level `include` and `fn` declarations. For example, save this as `helpers.sac`.

```text
fn double(value)
    return value * 2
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
    if event == "close"
        break
    end
    if event == "click:$ok"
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
    if event == "close"
        break
    end
    if event == "click:$greet"
        gui:value $name -> person
        gui:set $message "Hello, $person"
        gui:set $greet "Greet again"
    end
    if event == "submit:$name"
        gui:value $name -> person
        gui:set $message "Hello, $person"
    end
    if event == "select:$dark"
        gui:paint $swatch 263445
    end
    if event == "select:$light"
        gui:paint $swatch 82DCCC
    end
    if event == "change:$emphatic"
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

List indices start at 1. `$fruit` expands to all items separated by spaces. Use quotes around individual items with spaces when creating a list. Inside a multiline draft, `for item in fruit` iterates through the list. End the loop with `end`. Replace an item with `let fruit_2 = "pear"`.

`$name` and `${name}` read variables you define. In a saved script, `%0` is the script path and `%1`, `%2`, and so on are the arguments. `%argc%` is the argument count. Names between two percent signs are built-in runtime values. Common examples are `%cwd%` for the current directory, `%status%` for the last status code, `%status_text%` for the last run's status message, `%script_dir%` for the script folder, and `%stdin%` for the script's input.

### Strings, lists and dictionaries

Use `string` for one value and `text` for a stream of lines. Pass text directly, interpolate a string with `$name`, or pipe input. A string command removes one final line ending from piped text. A direct `->` capture keeps the result type. Ordinary text pipes receive one line per list item.

```text
string split "pear::apple::banana" delim=:: -> fruits
lists sort $fruits -> ordered
string join $ordered delim=", " -> summary
system echo $summary
```

This prints `apple, banana, pear`. The original `fruits` still starts with pear. Use `$name` to read a collection in a command. Leave the name after `->` bare. Quoting a delimiter lets it include spaces. A literal split preserves empty fields, including those at the start and end.

| Example | Result |
| --- | --- |
| `string upper apple` | `APPLE` |
| `string lower PEAR` | `pear` |
| `string trim "  pear  "` | `pear` |
| `string replace banana from=na to=NA` | `baNANA` |
| `string length banana` | Number 6 |
| `string slice banana start=2 count=3` | `ana` |
| `string contains banana value=nan` | Boolean true |
| `string starts banana value=ba` | Boolean true |
| `string ends banana value=na` | Boolean true |
| `string pad 7 width=4 side=left fill=0` | `0007` |
| `string format apple pattern="Fruit {}"` | `Fruit apple` |

Case conversion handles ASCII. Length, slicing and padding count bytes. Padding defaults to spaces on the right. Matching is literal and case-sensitive. Format inserts the input at each `{}`. To combine piped lines, use `files read names.txt | string join delim=", "`.

#### When to use the dollar sign

| Context | Example | Meaning |
| --- | --- | --- |
| Command input | `lists sort $scores -> ranked` | Read the list and save a sorted copy. |
| Typed item | `lists append $scores $amount -> more` | Keep the item's type. |
| Quoted item | `lists append $scores "$amount" -> labels` | Insert the displayed text. |
| SAC expression | `let first = scores[1]` | Use bare identifiers inside expressions. |
| New name | `tables import sales` | Give the imported table a name. |
| Command expecting individual arguments | `math sum $scores` | Expand the list into separate inputs. |

The collection form applies to an unquoted, standalone `$name`. Existing commands such as `lists sort scores` still work. Use the bare spelling for saved table names containing hyphens or starting with a digit. The main prompt suggests compatible collection names after `$`.

#### Work with typed lists

```text
let scores = [10, 1, 2]
lists append $scores expr="2 + 3" -> updated
lists insert $updated index=1 expr=7 -> expanded
lists sort $expanded order=desc -> ranked
lists slice $ranked start=1 count=3 -> top
lists reverse $top -> ascending
lists remove $ascending index=2 -> pair
lists show $pair
```

The final two lines of output are 5 and 10. Positions start at 1. Omit `count` to take the remainder. Use `lists append $fruits orange` for literal text or `expr=` for a typed expression. Sorting accepts all numbers or all strings. Each operation returns a new result. Use `-> scores` to replace a mutable binding deliberately. `lists drop $NAME` removes a list.

#### Read and combine dictionaries

```text
let defaults = {price: 4, names: ["pear", "plum"]}
let edits = {price: 5, active: true}
dict merge $defaults $edits -> current
dict keys $current -> fields
dict values $current -> items
dict lookup $current price -> price
dict remove $current active -> reduced
```

A merge keeps the first dictionary's key order, replaces matching values from the second and appends new keys. Here `price` is the number 5 and `items[2][1]` is the string pear. A missing key is an error. A present null value remains null. These examples use the normal 2 KiB SAC value limit, including collection metadata. Use `system help string`, `system help lists` or `system help dict` for the command tables.

### Save lists and tables

Use `lists collect` to store one item per input line in the current SAC environment. Collected lists work with `$fruits_count`, `$fruits_1`, and `for item in fruits` just like lists created with `list`. Use `lists show $fruits` to emit the items and `lists drop $fruits` to remove them.

```text
files read projects/data.txt | text field field=1 delim=space | lists collect fruits
lists show $fruits | text frequency
```

Use `tables collect` to keep a whole table, including its column names. A terminal can hold up to 16 named tables. Collecting under an existing name replaces it. Use `tables list` to see saved names and `tables drop $inventory` to remove a table. Use CSV redirection to keep a copy on disk.

```text
files list /Documents | tables collect inventory
tables show $inventory | rows select columns=name,bytes
tables show $inventory | rows values column=name | lists collect filenames
tables show $inventory | rows values row=1 | lists collect first_entry
tables show $inventory | rows csv > "inventory.csv"
```

`rows values row=1` emits the first data row, one cell per line, in column order. You can also capture a previously displayed table with `^ tables collect inventory`.

### Count and summarize table rows

```text
system echo "fruit,qty\napple,4\nbanana,2\napple,4\norange,7\nbanana,3" | tables import sales numbers=qty
tables show $sales | rows group by=fruit
tables show $sales | rows aggregate column=qty
tables show $sales | rows aggregate column=qty by=fruit -> totals
tables show $totals | rows select columns=fruit,average | rows json
```

`group` counts rows in order of first appearance. The example gives two apples, two bananas and one orange. `aggregate` returns count, sum, average, min and max. Without `by` it summarizes the whole column (5 values, total 20, average 4). With `by=fruit` the banana average is 2.5.

Use comma-separated keys such as `by=fruit,store`. Keys compare by cell type and exact content. Up to 4,096 groups fit, with at most seven keys for counts or three for summaries. Nulls, empty cells and automatic directory placeholders are skipped in numeric summaries. Other invalid numbers report the data row. With no numbers, count and sum are zero and the other statistics are null.

### Filter, deduplicate and rank a table

With the `sales` and `totals` tables from above, find the two fruits with the highest total quantity.

```text
tables show $totals | rows sort by=sum order=desc | rows take count=2 -> ranked
tables show $ranked | rows select columns=fruit,sum
```

Apple comes first with 8, then orange with 7. SAC can read the first total as `ranked[1].sum`. To see only purchases of four or more units and remove the repeated apple purchase, use the original sales rows.

```text
tables show $sales | rows filter column=qty op=ge value=4 | rows distinct
tables show $sales | rows filter column=fruit value=banana
tables show $sales | rows distinct by=fruit | rows values column=fruit
```

| Command | Behaviour |
| --- | --- |
| `rows filter column=KEY value=TEXT` | Exact, case-sensitive match. Use `op=ne` for unequal text or `op=contains` for a substring. |
| `rows filter column=KEY op=ge value=4` | Numeric comparisons accept `lt`, `le`, `gt` and `ge` for <, ≤, > and ≥. Invalid numeric cells report their data row. |
| `rows distinct` | Keep the first occurrence of each whole row. Add `by=fruit,qty` to compare just those keys. Types count, so number 1 and text "1" are distinct. Up to 4,096 distinct keys. |
| `rows sort by=KEY` | Ascending by default. Add `order=desc` to reverse the order. Ties keep their original order. |
| `rows take count=N` | Keep up to N rows. Zero keeps the column names and no data rows. |

For imported tables, ascending order places numbers before booleans, then text and finally nulls. Mark CSV numeric columns with `numbers=qty` when importing so 10 sorts after 2. Numeric comparisons and sorting use the SAC table number range of ±10¹². Filters skip nulls and missing directory sizes. Numeric comparisons also skip empty cells.

### Combine two tables

Use the fruit totals above and a saved price list. The price list calls its key `item`, so `right=item` tells the join which column to match against `fruit`.

```text
system echo "item,price\napple,10\napple,11\norange,5" | tables import prices numbers=price
tables show $totals | rows select columns=fruit,sum | rows rename from=sum to=units | rows join table=$prices on=fruit right=item kind=left -> priced
tables show $priced
```

| fruit | units | price |
| --- | ---: | ---: |
| apple | 8 | 10 |
| apple | 8 | 11 |
| banana | 5 | null |
| orange | 7 | 5 |

Both apple prices appear in their original order. The banana has no matching price, so `priced[3].price == null` is true. The default `kind=inner` omits unmatched rows. Leave out `right=` when the key names match.

- Keys must have the same type and exact value. Text matching is case-sensitive. Null keys never match.
- The result includes all input columns and skips the second copy of the key. Use `rows rename from=OLD to=NEW` to resolve a name conflict. A new name accepts 1–63 letters, digits, underscores or hyphens. The original tables stay unchanged.
- Select fewer columns before joining if the result exceeds eight columns. Each record must fit in 512 bytes and the joined table must fit the 2 MiB pipeline buffer.

### Calculate columns and inspect results

The `priced` table above has a missing banana price. Keep the positive prices, calculate each line total, then inspect the result.

```text
tables show $priced | rows filter column=price op=gt value=0 | rows compute name=total expr="row.units * row.price" -> invoice
tables schema $invoice
tables show $invoice | rows select columns=fruit,total | rows transpose
```

| column | row1 | row2 | row3 |
| --- | --- | --- | --- |
| fruit | apple | apple | orange |
| total | 80 | 88 | 35 |

`rows compute` appends one column to the result. Use lowercase field names after `row.` and quote the expression. It can read SAC variables, call built-in math functions and return a number, text, boolean or null. Use `numbers=` when importing numeric CSV columns. Filter out missing values before arithmetic. A calculation error identifies the data row and cancels the result. The input stays unchanged.

```text
let rate = 0.1
tables show $invoice | rows compute name=tax expr="round(row.total * rate)"
tables show $invoice | rows compute name=large expr="row.total >= 80" | rows schema
```

User function calls and command substitutions inside a calculation are unavailable. Each output row must fit in 512 bytes, with up to eight columns. Choose a new column name, or use `rows select` first to make room.

Use `tables schema $NAME` on a saved table or `rows schema` in a pipeline. Both return `name`, `type`, `values` (non-null count) and `nulls`. Types describe observed values. A column containing both numbers and text reports `mixed`. An all-null column reports `null`, and an empty table reports `unknown` for each column.

`rows transpose` preserves cell types and puts the original column labels in `column`. Each input row becomes one additional column, starting at `row1`. Use `rows take count=7` before transposing larger tables. Empty inputs still produce the column labels.

### Import CSV and export JSON

To load a spreadsheet, use the first row as column names. Choose numeric columns with `numbers=`. Other columns stay text, so an ID such as `007` keeps its leading zeros.

```text
files read /Documents/fruit.csv | tables import fruitData numbers=qty
tables show $fruitData | rows values column=qty | math sum
tables show $fruitData | rows json > /Documents/fruit.json
```

To try it without creating a file, run this at the main prompt.

```text
system echo "fruit,qty\napple,4\nbanana,2\napple,4\norange,7\nbanana,3" | tables import fruitData numbers=qty
stream from fruitData | stream map {row => row.qty} | math sum
tables show $fruitData | text match match=orange | rows json
```

The sum is 20. The last command prints `[{"fruit":"orange","qty":7}]`. Capture the JSON as one string with `-> result`. In the `data>` prompt, use `json` to export the working rows.

- CSV supports quoted commas, doubled quotes, embedded line breaks and empty cells. Use `numbers=qty,price` for several numeric columns. Use decimal digits with an optional minus sign, fraction or exponent. Empty cells and `-` placeholders remain text.
- Each record can have up to eight columns and 512 decoded bytes including one terminator per field. The encoded table must fit the 2 MiB pipeline buffer. A failed import preserves the previous table of that name and reports the record that failed.
- JSON preserves column names, row order and quoted text. Valid numbers in numeric columns are emitted without quotes. Empty tables produce `[]`. Each export needs one consistent schema with unique names.

### Import JSON tables

Use `format=json` for a JSON array of flat objects. Use the main prompt to import a file or pipe the result of another command.

```text
tables import orders format=json < /Documents/orders.json
tables show $orders | rows select columns=id,qty | rows json
tables show $orders | rows json | tables import copyOfOrders format=json
```

The first object sets the column order. Later objects must have the same keys in any order. To specify the column order yourself or import an empty array, supply `columns=id,qty`. The column names must be nonempty and unique even when compared without ASCII case distinctions.

Each cell retains its own JSON type. For example, `"007"` remains a string even if the next row contains the number `7`. Numbers, strings, booleans and `null` survive column selection, filtering and export. SAC uses lowercase field names, so a column called `Qty` is available as `row.qty`.

```text
system echo "[{\"id\":\"007\",\"qty\":4},{\"qty\":3,\"id\":\"008\"}]" | tables import items format=json
stream from items | stream map {row => row.qty} | math sum
```

This prints 7. The eight-column, 512-byte decoded record and 2 MiB table limits also apply to JSON. The reader accepts UTF-8 and JSON Unicode escapes. Nested objects or arrays, NUL characters and malformed input are rejected with a byte position. Existing tables are replaced only after the whole input passes validation. JSON export retains numeric spelling, while using those values in SAC expressions requires them to fit SAC's numeric range.

## Keep terminal settings and history

Use `terminal settings` to see your current preferences. Changes apply immediately in the main terminal. Use `terminal save` to keep them across sessions on writable storage.

```text
terminal prompt "DihOS {cwd}>"
terminal save
```

The terminal substitutes the current directory for `{cwd}` and adds a space at the end. Use `terminal prompt default` to restore the original prompt. The format accepts up to 95 printable ASCII characters.

### Command history

Up, Down and Ctrl+R restore the last 64 entries per prompt, including full multiline drafts at the main prompt. History saves after three seconds without a new entry, on close, or with `terminal save`. Closing the main terminal also releases the current directory, variables, tables and running attached jobs. Minimizing preserves the session.

- `terminal history off` stops collecting and saving new commands. Follow it with `terminal save` to keep this choice. `terminal history on` re-enables collection.
- `terminal history clear` clears recall for all prompts and removes both saved history copies. It does not erase the transcript, terminal log or files written by commands.
- History is stored as readable command text. Job input replies and script answers are excluded. Lines containing `wifi connect`, `password=`, `passphrase=` or `token=` are skipped. Other sensitive text can still be saved. Keep secrets out of command lines.

Terminal uses alternating checksummed files under `/Documents/Terminal` named `history.0`, `history.1`, `settings.0` and `settings.1`. It chooses the newest valid copy on startup. Protected paths and read-only disks can prevent saving. A RAM-backed boot volume loses its changes on reboot.

### Startup profile and exported variables

Run `terminal save` to create the Terminal directory under Documents, then use Dite to save this example as `/Documents/Terminal/profile.sac`.

```text
let amount = 21
export amount
fn twice(x: int)
    return x * 2
end
```

Enable the profile with `terminal profile on` and `terminal save`, then close and reopen Terminal. Only enable a profile you trust. It runs SAC commands every time the main terminal starts. It is disabled by default.

```text
let result = twice(amount)
system echo $result
```

This prints 42. A successful profile supplies globals, functions and imports for interactive SAC drafts. Profile declarations have a 64 KiB limit and count against script limits. Startup commands run once. If the profile fails, you can still use the prompt. Press Ctrl+C to interrupt a running profile. Use `terminal profile off` and `terminal save` to disable it.

`export amount` passes a copy of that global to subsequently launched SAC files. The child can use `amount` in expressions and `$amount` in shell arguments. Changes in the child stay local. `unexport amount` stops passing it to future scripts. Restarting a background job reuses the original snapshot. Exporting variables does not save them to disk.

### Find your own commands

For a file named `/Documents/Commands/tools/greet.sac`, set the search directory and check which script will run.

```text
terminal path /Documents/Commands
system resolve tools greet
tools greet
terminal save
```

Built-in commands take priority over script lookup. The terminal checks the extra directory for `group/action.sac` before `/OS/System/Programs/Shell`. Use `terminal path default` to remove the extra directory.

## Switch between built-in prompts

Open a tool by typing its name. Inside a tool, use `enter NAME` to open another. Each prompt starts quietly. Type `help` for its commands, then `quit` or press Ctrl+D to return one level.

```text
data
load /Documents
enter math
6 * 7
quit
show
quit
```

Here `show` still displays the original directory rows. Nested prompts also preserve a selected archive and job watches. Each built-in prompt keeps its own history. A prompt already on the stack cannot be opened a second time.

`network` offers `status`, `dhcp` and `get`. `process` offers `list`, `status` and the normal process launch actions. Type `help status` in either prompt for its usage. Developer-only commands stay outside these prompts.

## Make a SAC subshell

Run the [inventory example](../OS/System/Programs/inventory.sac) with `system run /OS/System/Programs/inventory.sac`. Enter these commands one at a time.

```text
help add
add "red apple" 4
add pear
reports
total
count
quit
quit
```

The report shows 5 units in 2 deliveries. The first `quit` returns to `inventory>`. The second finishes the example. Its counts last for this run.

For a smaller example, submit this as one multiline SAC draft.

```text
let units = 0
shell inventory
    command add(name: string, quantity: int = 1)
        # Receive stock. Quote names containing spaces.
        units += quantity
        system echo Received $quantity of $name
    end
    shell reports
        command total()
            system echo Units $units
        end
    end
end
system echo Final count $units
```

- Reaching `shell` opens a prompt in the current terminal. Execution continues after its `end` when you leave. The run must be in the foreground.
- A shell contains command definitions and nested shells. Only those names, `help` and `quit` are available. Command bodies can call SAC functions and ordinary DihOS commands. Use `try` and `catch` to handle runtime errors.
- The command signature supplies argument types and defaults. A comment on the first line of the body appears in help. Incorrect arguments show usage and leave the prompt open. Tab completes local names, including after `help `.
- Up, Down and Ctrl+R recall commands separately for each custom prompt during this run. Answers to `input` do not enter that history. Ctrl+D leaves one prompt. Ctrl+C cancels the entire script.
- A script may define up to eight shells. Commands share the script function budget. Their local names can overlap SAC keywords, so `add` in the example works independently of SAC arithmetic.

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
### Start a background pipeline

At the main prompt, put a space and `&` at the end of a single line. The terminal prints a job ID and gives you the prompt back. For example, if it prints 1, enter the following commands.

```text
stream range 1 to 10000 | math sum &
jobs
wait 1
output 1
clear
quit
```

The sum is `50005000`. A pipeline runs in its own session with a copy of the current directory and SAC variables. Changes stay in that job. Saved terminal tables and interactive tools are unavailable. A quoted `"&"` is ordinary text. Use `system run /Documents/TerminalPractice/check-in.sac &` to start a saved script with literal arguments. Saved scripts keep their usual independent environment.

### Follow a job or wait for it

Enter these controls inside `jobs>`. The terminal continues scheduling other work.

| Command | Effect |
| --- | --- |
| `foreground 1` | Take ownership of a detached job, resume it if paused, show retained output, then follow new output and answer script questions. |
| `background` | Leave foreground or wait mode and return to the jobs prompt. The job keeps its ownership. |
| `background 1` | Resume a paused job in the background. |
| `wait 1` | Wait quietly until completion, pause or a request for input. Show status and return to the jobs prompt. |
| `cancel 1` | Stop an active or paused job and release its working resources. |

At `job input>`, enter `:background` to leave the question unanswered. At `foreground>` or a foreground input question, Ctrl+C cancels the job. At `waiting>`, Ctrl+C ends only the wait. Use `watch 1` instead if you want to issue other jobs commands as output arrives.

Foreground control uses the existing background runner. It cannot open GUI windows. A single synchronous command may still delay other work until it yields.

### Inspect or restart a script

Inside `jobs>`, use `info 1` to check a script's original working directory, file path, parent step count and total output bytes. For a copy, `info` shows progress. `restart 1` reruns a completed, failed or cancelled SAC script or pipeline. Cancel an active job first. File copies cannot be restarted this way.

Restart reads a saved script again from its original path with the original arguments. Inline pipelines reuse their original source and variable snapshot. Both start in the original directory. A successful restart replaces the old entry and its output with a new job ID owned by this terminal. Read any output you need first. If loading fails, the old entry stays available.

### Run SAC functions concurrently

Enter this example as one multiline draft or save it as a SAC script. Each `async` starts an ordinary function. The two calls can progress independently.

```text
fn scale(x: int, k: int = 2) -> int
    wait 0.01
    return x * k
end
async scale(3) -> first
async scale(5, 4) -> second
await all(second, first) -> results
assert results[1] == 20
assert results[2] == 6
async scale(9) -> last
await last -> result
system echo Result $result
```

The last line prints `Result 18`. `await all` keeps the order you list the tasks in. `await first` without a target discards the result. A failed task raises an error at `await`, where the parent can use `try` and `catch`.

- Task names belong to this script run. You can have two outstanding tasks and reuse a name after collecting the result. Uncollected tasks are cancelled when the parent exits.
- Each task gets a copy of global bindings and the current directory. Pass local values as arguments. Output goes to the parent's terminal or job buffer. Tasks share the filesystem.
- Tasks take turns with the parent. They can sleep and call other functions. A task cannot launch another task, ask for terminal input or open GUI windows. Use a scheduled script or draft for `async`. Buffered script calls cannot start tasks.

### Pause a job or keep it after closing Terminal

In `jobs>`, replace 1 with the ID shown by `list`. These controls work for SAC scripts and file copies.

```text
pause 1
status 1
resume 1
detach 1
quit
```

The Owner column shows `here`, `other` or `detached`. Leaving the jobs prompt or minimizing the window keeps jobs alive. Closing the terminal cancels its attached jobs and discards their output. Use `detach 1` first to keep a job until you reconnect during the same boot. A paused job stays paused. A script waiting for input stays at its question.

In another terminal, enter `jobs`, then `list` and `attach 1` to take ownership. If the script is waiting for input, type your answer next. The special reply `:detach` leaves just the input prompt. To release ownership too, enter `detach 1` back at `jobs>`.

You can inspect or watch another terminal's jobs. To control one, detach it in the original terminal first. `clear` removes finished jobs owned here or detached. Paused copies keep their temporary file and reserve their destination. Pause takes effect between scheduler steps and does not stop a sleep timer.


## Find files by pattern

```text
files find /Documents pattern=*.sac kind=file ignore_case=yes
files find /Documents pattern=projects/**/report?.csv max=12
files find /Documents pattern=*.sac view=table | rows select columns=name,path | rows json
files find /Documents kind=dir view=table -> folders
files tree /Documents max=2
```

- `name=report` matches a literal substring. `pattern=` matches the entire name. `*` matches zero or more characters and `?` matches one character. Matching is case-sensitive unless you choose `ignore_case=yes` for ASCII letters.
- A pattern without a slash matches at every depth. A slash makes it relative to the starting directory. A whole `**` component matches zero or more folders. For example, `projects/**/report?.csv` matches both `projects/report1.csv` and `projects/2026/reportA.csv`.
- The starting path is depth zero and its direct children are depth one. `files find` defaults to depth 6 and accepts 0 through 16. `files tree` defaults to 4 and accepts 0 through 12.
- Plain search yields one full path per line and captures as a list. `view=table` gives Type, Depth, Name and Path. A search with no matches succeeds with an empty result. Unreadable paths fail with a diagnostic. Patterns are local to `files find` and do not expand in commands that edit files.

### Preview and copy a batch

```text
files find /Documents pattern=*.sac kind=file | files copy-to /Backup
files find /Documents pattern=*.sac kind=file | files copy-to /Backup apply=yes
```

Create the destination folder first. The first command previews a Source and Destination table. Append `-> preview` to the first command to access `preview[1].destination` in SAC. The second command repeats the search and checks before copying. Each input line is a literal path. Blank lines are skipped. Up to 256 files are accepted within the pipeline size limit.

All files go directly into the destination folder using their original names. Missing sources, duplicate names, existing targets and protected destinations without `unsafe=yes` stop the batch before copying. Even with `unsafe=yes`, existing files are never replaced. If a write fails partway through, earlier copies remain and the command reports how many finished.

## Work with tar archives

Choose `.tar.gz` or `.tgz` to compress an archive with gzip. Use `.tar` to keep it uncompressed. A directory source includes its name, its contents and any empty subdirectories.

```text
archive create /Documents/backup.tar.gz /projects
archive list /Documents/backup.tar.gz | rows sort by=bytes order=desc
archive inspect /Documents/backup.tar.gz
archive extract /Documents/backup.tar.gz /Backup
archive extract /Documents/backup.tar.gz /Backup apply=yes
```

Create the destination folder first. The example restores the project into `/Backup/projects`. Extraction previews the names, sizes and destination paths unless you set `apply=yes`. The selected destination folder may already contain unrelated files. Each top-level name from the archive must be new. DihOS checks all paths, including inferred parents, before writing. `unsafe=yes` permits a protected destination. It never permits overwriting files or merging into existing directories. If storage fails during extraction, completed entries remain.

### Keep an archive open

Enter `archive` on its own to switch to the `archive>` prompt in this terminal. It has its own history. Enter `help` to see the commands.

```text
archive
open /Documents/backup.tar.gz
list
inspect
extract /Backup
close
quit
```

`open` checks the archive and remembers its absolute path. Later commands reopen that path, so they read the current contents. `close` clears the selection and `quit` returns to the main prompt. An explicit archive path works without a selection. To confirm a preview, enter `extract /Backup apply=yes` before closing. Use the main prompt for pipelines and captures.

### Formats and limits

- Directory names end in `/` in listings. Inspect reports the format, regular file count and total payload bytes. Ordinary tar checksums cover headers. Gzip also verifies the payload CRC and expanded size.
- Up to 23 source arguments, 256 entries including directories and 16 path components. Names must be printable ASCII and unique ignoring case. Ustar provides a 100-byte name and an optional 155-byte directory prefix. Creation uses fixed permissions and timestamps.
- The gzip reader accepts one member and allocates memory for the expanded tar, up to 32 MiB including headers and padding. The writer compresses in chunks. Plain tar reads directly from storage. Both run synchronously.
- Links, absolute paths, parent traversal, extended headers, ZIP and other compression formats are unsupported.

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

### Keep diagnostics separate

A normal pipe sends results to its next stage. Shell warnings and errors stay on the terminal. Use `2>` to create a new diagnostic log and `2>>` to append. Leave a space before the `2` and keep it attached to the `>`. Quote the whole operator to print it literally.

```text
files read /Documents/missing.txt | text count 2> /Documents/errors.txt
math eval sqrt(-1) 2>> /Documents/errors.txt || system echo "Calculation failed"
files read /Documents/errors.txt
```

The shell opens the log before the pipeline runs. An existing log needs `2>>`. A skipped branch of `&&` or `||` leaves the filesystem alone. Use different paths for input, results and diagnostics. A protected destination needs its own `unsafe=yes` after the path. A failed command keeps its failure status even when its diagnostics go to a file.

Use `|&` when a shell text command should inspect both results and diagnostics. The next example prints a count of one and then `Handled`. The original failure still triggers `||` and prevents publishing a failed capture or result file.

```text
math eval sqrt(-1) |& text count || system echo Handled
```

Merged output uses the bounded text pipeline. Convert tables with `rows csv` or `rows names` before merging. Typed SAC streams keep values separate from error text and support `2>` and `2>>` for failures that escape the stream. Use `try` and `catch` to recover. The script below logs the failing line and prints `91` because the assignment never completed.

```text
let total = 91
try
    stream range 1 to 3 | stream map {x => 1/(x-2)} -> total 2>> /Documents/errors.txt
catch err
    system echo $total
end
```

Syntax errors detected before the log opens and errors opening the log itself appear on the terminal. An unhandled failure still stops a script. Redirection inside `$(...)` remains unsupported.

### Pick a field from each line

```text
files read projects/data.txt | text field field=1 delim=space
system echo "apple :: 4" | text field field=1 delim=" :: "
```

Fields start at 1. A delimiter is the text between fields. The default is a comma. Use `delim=space` for runs of spaces or tabs, `delim=tab` for a single tab separator, or quote an exact delimiter string. Use `delim=literal:space` to split on the letters in the word `space`. Lines without the requested field are skipped.

### Six runnable SAC examples

Start with `files go /OS/System/Programs/Examples`. Enter one command at a time. Open `dite README.txt` for experiments and expected results, or `dite fruit.sac` to inspect a script.

| Command | What to look for |
| --- | --- |
| `system run fruit.sac` | Delimited text, frequency counts, list capture and an average |
| `system run signal.sac` | A repeating generator, a custom filter, a lambda and two batches |
| `system run forecast.sac` | A relative library import, typed functions and a deliberately bad station reading |
| `system run workers.sac` | Two cooperative tasks and ordered results from `await all` |
| `system run score.sac` | A custom prompt. Try `blue 3`, `gold`, `show` and `quit`. |
| `system run lights.sac` | A window with styled buttons, shapes and a click loop |

The [example guide](../OS/System/Programs/Examples/README.txt) includes one change to try in each example. Keep `lib/weather.sac` next to the scripts in its `lib` subfolder.

### Benchmark SAC on your hardware

Run the [benchmark](../OS/System/Programs/sac_bench.sac) from an idle terminal on the updated kernel.

```text
system run /OS/System/Programs/sac_bench.sac
```

The script times 3,000 branch iterations, 500 function calls and a 10,000-item stream separately. Wait for `SAC Bench v1 PASS`. The script checks 4,500, 250,500 and 50,005,000 before reporting success. It writes no test files. Ctrl+C stops it.

Warm up once. Run five more times under the same power and desktop conditions. For each row, sort the five millisecond values and keep the middle one. Lower times are faster. Record the kernel build alongside the results. Compare the same workload and device across builds. A zero means the measurement was shorter than the timer resolution.

Use `%milliseconds%` in your own drafts for elapsed time. It reads the monotonic clock. Subtract before printing so terminal output stays outside the timed section. The result includes time spent waiting for the desktop to schedule your script. Script loading happens before the first timer read.

```text
let started = %milliseconds%
stream range 1 to 10000 | math sum -> result
let elapsed = %milliseconds% - started
assert result == 50005000
system echo $elapsed ms
```

See the [practice and hardware checklist](sac2/integration.md) for the host benchmark, USB setup and more exercises.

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
| Add the second column | `files read projects/data.txt \| text field field=2 delim=space \| math sum` | 20 |
| Average the second column | `files read projects/data.txt \| text field field=2 delim=space \| math average` | 4 |
| Save sorted output | `files read projects/data.txt \| text sort > projects/sorted.txt` | New text file |

Use `system help text field` or `system help text frequency` for command arguments and an example. Use `files append notes.txt "Another note" newline=yes` to start an appended entry on a new line when necessary. Performance diagnostics go to the terminal log without appearing in scrollback.

### Calculator

Enter `math` to open the `math>` prompt. Type `help` to list actions, `help sqrt` for one operation and `quit` to return. The calculator accepts `sqrt(9) + 4^2` and `average 1 2`. From the main prompt, prefix commands with `math`.

```text
math eval "sqrt(144) + 2^3"
math sin 90 unit=degrees
math eval "exp(ln(7))"
math gcd 54 24
math average 2 3 | math sum
let scores = [4, 2, 4, 7, 3]
let averageScore = mean(scores)
system echo $averageScore
```

The public statistics commands moved from `numbers` to `math`. Use `math sum` and `math average` in place of the former text shortcuts. `text frequency` still counts occurrences. Trig defaults to radians. SAC real expressions use double precision, a magnitude limit of 10^12 and up to six displayed decimal places. Whole-number statistics retain their separate signed 64-bit input support. Decimal statistics scale to a common precision that must fit the same integer range.

### Scientific calculations

Use the same function names in SAC and the calculator. In a command, separate arguments with spaces. In an expression, put them inside parentheses with commas.

| Calculation | Command | SAC expression | Result |
| --- | --- | --- | --- |
| Angle of a point | `math atan2 1 -1 unit=degrees` | `degrees(atan2(1, -1))` | 135 |
| Cube root | `math root -27 3` | `root(-27, 3)` | -3 |
| Fractional power | `math pow 81 0.25` | `81^0.25` | 3 |
| Hypotenuse | `math hypot 3 4` | `hypot(3, 4)` | 5 |
| Logarithm | `math logbase 81 3` | `logbase(81, 3)` | 4 |
| Speed | `math convert 72 from=km/h to=m/s` | `convert(72, "km/h", "m/s")` | 20 |

`unit=degrees` changes the input to `sin`, `cos` and `tan`, or the output of `asin`, `acos`, `atan` and `atan2`. The default is radians. Give `atan2` the y coordinate first. In expressions, use `radians(90)` or `degrees(pi/2)`. Hyperbolic functions `sinh`, `cosh` and `tanh` take plain numbers. For logarithms, `ln` uses base e, `log` base 10 and `log2` base 2.

Use `e` or `E` between the mantissa and the exponent. The calculator displays nonzero magnitudes below 0.000001 in scientific notation. A pipe supplies the first argument to a calculator operation. Keep intermediate calculations in one expression to avoid display rounding.

```text
math eval 2.5e-8 | math mul 1E+9
math eval 90 | math sin unit=degrees
let speed = convert(72, "km/h", "m/s")
math convert $speed from=m/s to=mph
```

Use two units from the same row. Spelling and case matter. For example, `MB` is 1,000,000 bytes and `MiB` is 1,048,576 bytes.

| Quantity | Units |
| --- | --- |
| Length | `mm cm m km in ft yd mi` |
| Mass | `mg g kg oz lb` |
| Time | `ms s min h day` |
| Speed | `m/s km/h mph` |
| Angle | `rad deg turn` |
| Temperature | `C F K` |
| Volume | `ml l m3` |
| Storage | `B kB MB GB KiB MiB GiB` |

### Convert integer bases

Use `binary`, `octal`, `decimal` or `hex`, or their base numbers `2`, `8`, `10` and `16`. Base conversion shares the SAC magnitude limit of 10^12. It accepts signed integers and optional matching `0b`, `0o` and `0x` prefixes.

```text
math convert 255 from=decimal to=hex
math convert FF from=hex to=binary
math convert 0b1010 from=2 to=10 | math add 5
let bits = convert(10, "decimal", "binary")
let number = convert(bits, "binary", "decimal")
```

The commands print `FF`, `11111111` and `15`. In SAC expressions, quote literal nondecimal digits, as in `convert("FF", "hex", "decimal")`. Decimal output is a number. Other bases produce strings, including when all the digits happen to be decimal characters.

### Work with numbers and variables

```text
let num = 2
math sum $num 5 -1
math average 2 3
math min 2 5 -1
math max 2 5 -1
let fruit = "apple"
files read projects/data.txt | text match match="$fruit"
```

Use `system help math` to see the numerical commands. Give them signed integers or decimals with up to six fractional digits directly or pipe one number per line. Quotes keep an expanded variable containing spaces together as one argument. A filter such as `text match` still takes its source from a pipe or a retained result. Its `match=` argument can come from a variable.

`math count` counts values, `math range` gives max minus min, and `math median` gives the middle value after sorting. `math variance` and `math stddev` use the population formula. `math summary` shows these descriptive statistics together except for the median. Mean and spread are rounded to three decimal places. Median accepts up to 65,536 values.

```text
let scores = [4, 2, 4, 7, 3]
math summary $scores
math median $scores
```

### Typed streams

Type `system help stream` for the command table or `system help stream reduce` for a single action. A stream feeds one item at a time through its stages. Without a capture, the terminal prints each item as it arrives.

```text
let scores = [4, 2, 4, 7, 3]
$scores | stream filter {x => x >= 4} | stream map {x => x^2} | math sum -> total
system echo $total
```

This keeps 4, 4 and 7, squares each number and prints 81. `$scores |` is shorthand for `stream from scores |`. The source can also be a list literal or a named table. Table rows arrive as dictionaries.

```text
files list /Documents -> inventory
stream from inventory | stream filter {row => row.type == "File"} | stream map {row => row.bytes} | math sum
tables drop inventory
```

| Stage | Effect |
| --- | --- |
| `stream range 1 to 9 step 2` | Generate 1, 3, 5, 7, 9. Without a step, count up or down by one. |
| `stream lines "/projects/data.txt"` | Read text lines from a quoted path or string variable. |
| `text field field=2 delim=space` | Extract the second field from each string. Missing fields are skipped. |
| `stream skip 2` | Discard the first two items that reach this stage. |
| `stream take 5` | Stop upstream work after five items reach this stage. |
| `stream filter {x => x > 0}` | Keep items for which the expression is true. |
| `stream map {x => x^2}` | Replace each item with the expression result. |
| `stream distinct` | Keep the first occurrence of each value in input order. |
| `stream batch 3` | Emit lists of three items. Keep a shorter final list. |
| `stream flatten` | Expand one level of lists. Empty lists produce no items. |
| `stream inspect` | Finish the pipeline and return a dictionary of type counts. |
| `stream count` | Return the number of items, including zero for empty input. |
| `stream collect` | Build one list for display or capture. |
| `stream reduce 1 {a,x => a*x}` | Start at 1 and multiply by each item. Empty input returns the starting value. |
| `math sum`, `math average`, `math min`, `math max` | Reduce numbers or numeric strings. An empty sum is zero. The others require at least one value. |

To read the fruit exercise in groups of two, run these lines in a draft.

```text
stream lines "/projects/data.txt" | text field field=1 delim=space | stream distinct | stream batch 2 -> groups
stream from $groups | stream flatten | stream inspect -> report
system echo "Unique names $report.strings"
```

The first result contains `[["apple", "banana"], ["orange"]]`. Flattening it produces three strings. Inspection returns `count`, `numbers`, `strings`, `booleans`, `nulls`, `lists`, `dicts` and `tables`. Only top-level items count.

`distinct` compares numbers by value and keeps text separate from numbers. It stores up to 4,096 keys within 256 KiB. A batch size must be a positive integer up to 170. Each resulting list still has to fit the 2 KiB SAC value limit including type data. Flatten expects a list at every step. Use `stream take` to stop reading early.

Capture with `->` or `$(...)`. An unreduced sequence becomes a list, even for one item or no items. A failed pipeline leaves an existing target unchanged.

```text
files read /projects/data.txt | text field field=2 delim=space | stream take 3 | math sum
let first = $(stream range 1 to 1000000000 | stream take 3)
assert first[3] == 3
```

The fruit example prints 10 for the first three rows. Starting with `files read` selects this path when the pipeline contains an explicit `stream` stage. Use `stream lines` for a file pipeline that only needs field extraction and a math reduction.

### Reuse a displayed result

At the main prompt, use `^` for the previous result, `^2` for the result before that, or `^^` for retained output. You can include a pipe after the selector. This example counts files in the last directory listing.

```text
files list /Documents
^ stream filter {row => row.type == "File"} | stream count
```

Table headers supply lowercase field names and do not count as rows. Plain lines are strings. A combined `^^` snapshot can contain both kinds. Use a single result when your lambda expects a particular schema. Saved scripts cannot read terminal history this way.

### Save a typed stream

```text
stream range 1 to 10000 | stream map {n => n^2} > /Documents/squares.txt
stream range 10001 to 10100 | stream map {n => n^2} >> /Documents/squares.txt
```

`>` creates a new file and refuses to replace an existing file. `>>` appends. A stream writes one line per item, or a single line for a reduction. The output buffer flushes in 4 KiB blocks. File protection checks still apply. Use different input and output paths. A failure or cancellation attempts to remove a new file or truncate an append to its original size. A storage failure can prevent rollback.

### Generators

A generator is a SAC function called with `stream generate`. Each `yield` passes one value to its consumer and gives control back to the script runner. The consumer can finish before the generator reaches the end.

```text
fn counting(n: int)
    while true
        yield n
        n += 1
    end
end

stream generate counting(1) | stream take 5 | stream reduce 1 {a,x => a*x} -> product
system echo $product
```

The product is 120. The infinite loop stops at 5 and the function runs its deferred commands. A generator can pause for input. Ctrl+C cancels the script and releases its stream resources.

### Write a pipeline stage

A function can read one item at a time with `for item in stdin`. Use `yield` to send a value to the next stage. The function runs once per pipeline. It can skip items, yield several results per item or stop reading with `break`.

```text
fn largeFiles(minimum: int = 1024)
    for file in stdin
        if file.bytes >= minimum
            yield file.name
        end
    end
end

files list /Documents | largeFiles 4096 | stream take 10 -> names
system echo $names
```

This captures up to ten names in directory order. Omit `4096` to use the default threshold of 1,024 bytes. In typed pipelines, `files list` yields records with `type` (`File` or `Dir`), `bytes` (zero for directories) and `name`. Use `yield file` to keep the complete record. The ordinary directory listing still displays a table.

A stage can also read file lines, ranges, lists, typed tables or replayed output. Use shell arguments after the function name. Imported functions use `alias:name`. The input cursor advances only when the loop requests another item. A second loop continues where the previous loop stopped.

Chain functions by adding another pipe. This example uses the `counting` generator above and calls the same function twice with different arguments.

```text
fn scale(factor: int)
    for n in stdin
        yield n * factor
    end
end

stream generate counting(1) | scale 2 | scale 3 | stream take 4 | math sum -> total
system echo $total
```

The four values are 6, 12, 18 and 24. The sum is 60. Each stage keeps its own arguments, local variables and loop position. After the fourth value, `take` stops the pipeline and releases the suspended stages.

A function can run a nested pipeline in its own body. Chains and nested calls share the script call depth limit. Each segment between functions can have up to 12 built-in transformations. Cancellation releases nested readers and runs deferred commands.

Stream lambdas use built-in expressions and caller variables. Put calls that need to suspend in a generator body. File input reads 4 KiB blocks with at most 2,047 bytes per line. Captured lists share the 2 KiB binding limit. For larger results, reduce the stream, redirect it to a file or print the items as they arrive. The runner processes up to 16 source items per step. Scheduled streams have no lifetime step limit.

### Stream a large file

```text
files read /Documents/big.txt | text match match=ready | text count
files read /Documents/big.txt | text match match=ready | text head lines=20 > ready.txt
text field field=2 delim=space < /projects/data.txt | math sum
```

Use `< path` to feed a file into the first command. The last example takes the second field of each fruit row and prints 20. These file pipelines process 4 KiB chunks. A supported chain can use `text match`, `text field`, `text head` and a final `text count` or `math sum`, with optional redirection. Filtering accepts individual lines up to 64 KiB. Counting directly from a file also works with longer lines. Other producers and filters use the existing buffered pipeline. The file pipeline runs in the current command until it finishes.

## Search pickers

Press Ctrl+R in the shell to search command history. Use `files pick [path]` to search files in a folder and open one in Dite. Type to filter, use the arrows to select, and press Enter to choose or Escape to go back. A history choice fills the command line for editing. The main prompt, data, and jobs each keep their own history. Use Up and Down to recall commands or Ctrl+R to search. Tab accepts the grey completion for the active prompt.

## SACX full-screen text apps

Check `SACX_API_HAS(api, terminal)` before calling the terminal API. A visible app terminal can enter the grid with `SACX_TERMINAL_ENTER`. Query the dimensions with `SACX_TERMINAL_SIZE`, clear the grid, draw ASCII cells with foreground and background colors, and use `SACX_TERMINAL_PRESENT` to display the result.

Call `SACX_TERMINAL_POLL` from an update callback until it returns zero. It returns one event at a time. Key events carry a USB HID usage, modifiers, and ASCII text when available. On resize, query the dimensions and redraw. On overflow, discard any application-maintained held-key state. Call `SACX_TERMINAL_LEAVE` to return to the transcript. Task exit and cancellation also release the grid.

Each cell has its own foreground and background color.
