# SAC 2.0 command reference

This is a proposed inventory, including retained commands. Check the [current guide](../terminal.md) for commands available today. Use the [language specification](language-spec.md) for expression rules and capture types.

## Shell operators

| Syntax | Action |
| --- | --- |
| `a \| b` | Stream typed results downstream |
| `a -> result` | Save the declared result after success |
| `a > path`, `a >> path` | Write or append output under path protection rules |
| `a < path` | Supply file input |
| `2>`, `2>>`, `\|&` | Write errors, append errors or combine errors with output |
| `&&`, `\|\|`, `;` | Continue on success, on failure or in sequence |
| `&` | [Start a background pipeline](../terminal.md#start-a-background-pipeline) at the main prompt |
| `^`, `^3`, `^^` | Reuse the last, third previous or retained results |
| `$(...)`, `${...}` | Capture a command or interpolate an expression |
| `=>` | Introduce a lambda body |

## Math

Use `system help math` to list operations and `system help math eval` for one operation. Enter `math` alone for the calculator. The three entry points share one engine.

```text
math eval "(2 + 3)^4"
math average 2 3 | math sum
math sin 90 unit=degrees
math atan2 1 -1 unit=degrees
math root -27 3
math eval 2.5e-8 | math mul 1E+9
math convert 72 from=km/h to=m/s
math convert 255 from=decimal to=hex
```

| Area | Proposed coverage |
| --- | --- |
| Arithmetic | eval, add, sub, mul, div, mod, pow, root, sqrt, abs, round, floor, ceil, trunc |
| Scientific | sin, cos, tan, asin, acos, atan, atan2, sinh, cosh, tanh, hypot, log, log2, logbase, ln, exp, pi, e, tau |
| Statistics | count, sum, average, mean, min, max, range, median, mode, variance, stddev, summary, percentile, quartiles |
| Integers and conversions | gcd, lcm, factorial, base, angle and physical unit conversions |

See the [scientific calculator guide](../terminal.md#scientific-calculations) for supported units and expression syntax. Preserve integer precision within the supported range. Explain angle units, approximation, domain restrictions and unsupported expressions in help. Keep literal text matching and frequency counting in `text`.

See [CSV import and JSON export](../terminal.md#import-csv-and-export-json), [JSON table import](../terminal.md#import-json-tables) and [recursive search](../terminal.md#find-files-by-pattern) for current syntax. `tables import` defaults to CSV. Use `format=json` for flat arrays of objects.

## Command families

| Family | Retained and proposed operations |
| --- | --- |
| files | here, go, list, read, write, append, copy, move, remove, find, tree, rename, sync, size, diff, patch, watch, temporary, search, browse, pick |
| text | match, count, field, frequency, sort, unique, head, tail, regex, replace, split, join, trim, number, reverse, wrap, format, follow, difference, page |
| string | upper, lower, length, replace, split, slice, trim, contains, starts, ends, join, pad, format |
| lists | collect, show, drop, append, remove, insert, reverse, sort, slice |
| dict | keys, values, lookup, merge, remove |
| rows | where, filter, select, values, names, take, sort, csv, json, group, aggregate, join, distinct, rename, compute, transpose, schema |
| tables | collect, list, show, drop, import, export, schema, view |
| stream | filter, map, reduce, take, skip, flatten, collect, distinct, batch, inspect |
| archive | Create, list, inspect, compress and extract |
| jobs | [Available](../terminal.md#pause-a-job-or-keep-it-after-closing-terminal) — list, status, copy, pause, resume, watch, unwatch, output, reply, attach, detach, foreground, background, wait, cancel, clear, info, restart |
| env | list, get, set, remove, clear, export, import, path add |
| history | list, search, clear, remove, run |
| terminal | [settings, prompt, path, profile, history, save](../terminal.md#keep-terminal-settings-and-history) |
| system | help, run, echo, status, protect, monitor and existing OS operations |

### Streams and archives

- `stream distinct` keeps first occurrences. `stream batch N` groups items into lists, including the final partial list. `stream flatten` expands one level. `stream inspect` returns a dictionary with counts by type. See [typed streams](../terminal.md#typed-streams).
- `archive create PATH SOURCE... [unsafe=yes]` packs files and directory trees into ustar. Output names ending in `.tgz` or `.tar.gz` select gzip. `archive list PATH` and `archive inspect PATH` report its contents and totals.
- `archive extract PATH FOLDER [apply=yes] [unsafe=yes]` previews by default. Existing files are never overwritten. See [tar archives](../terminal.md#work-with-tar-archives). Enter `archive` for a quiet interactive prompt. Use `open PATH`, `list`, `inspect`, `extract FOLDER`, `close` and `quit`.

### String and collection commands

Use `$name` to supply a collection and `-> name` to capture a result. Examples include `lists sort $scores -> ranked`, `lists append $scores $value -> updated`, `stream from $scores | math sum`, `dict merge $defaults $changes -> settings` and `tables show $sales | rows join table=$prices on=fruit`. Bare collection names remain supported.

- `string` accepts a text argument or piped text. `string split TEXT delim=DELIMITER` keeps empty items. `string join $LIST delim=DELIMITER` also accepts piped lines in place of LIST.
- `lists append` and `lists insert` accept literal text or `expr=EXPRESSION`. Use `index=N` for insert and remove, `start=N [count=N]` for slices and `order=asc|desc` for sorting. Positions start at 1.
- `dict keys`, `dict values`, `dict lookup $NAME KEY`, `dict remove $NAME KEY` and `dict merge $NAME $OTHER` preserve native types on capture. See the [worked examples](../terminal.md#strings-lists-and-dictionaries).

### Table summaries and batch copies

- `rows compute name=NAME expr="row.qty * row.price"` adds a scalar column using SAC expressions and lowercase field names. Built-in math and session variables are available. See [Calculate columns and inspect results](../terminal.md#calculate-columns-and-inspect-results).
- `rows schema` inspects piped data and `tables schema $NAME` inspects a saved table. Both report each column's observed type, non-null count and null count.
- `rows transpose` converts up to seven rows to typed columns named `row1` through `row7`, preceded by the original labels in `column`.
- `rows rename from=KEY to=NAME` changes one column label in the output. Other columns retain their names. Duplicate labels are rejected case-insensitively.
- `rows join table=$NAME on=KEY [right=KEY] [kind=inner|left]` matches one typed column against a saved table. The right key defaults to the left key name. Each input row produces one result per match in saved order. Left joins preserve unmatched rows with nulls. Null keys never match. See [Combine two tables](../terminal.md#combine-two-tables).
- `rows filter column=KEY value=VALUE [op=eq|ne|contains|lt|le|gt|ge]` tests text equality by default. Ordering comparisons use numbers.
- `rows distinct [by=KEY,...]` keeps the first row for each typed key combination, defaulting to the full row.
- `rows sort by=KEY [order=asc|desc]` gives stable ordering on a replayed table. `rows take count=N` keeps a prefix, including an empty table for zero.
- `rows group by=KEY[,KEY...]` counts rows per distinct combination in first-seen order.
- `rows aggregate column=VALUE [by=KEY[,KEY...]]` returns count, sum, average, min and max for numeric cells.
- `files find` supports `*`, `?`, bracket sets and recursive `**`. Pipe file paths to `files copy-to FOLDER [apply=yes] [unsafe=yes]` to preview or copy up to 256 files into an existing folder. Each destination is checked. Existing files are never overwritten.
- Destructive batch operations remain planned. Check affected protected descendants and preview affected paths.

## Interactive environments

Entering a shell shows its prompt. `help` lists available actions. `quit` or Ctrl+D returns to the caller. Complete ordinary commands only where allowed. Give each mode its own history and retain the current draft on return.

| Shell | Purpose |
| --- | --- |
| math | Evaluate scientific expressions and summarise data |
| data | Load, filter, sort, group, aggregate and export tables |
| jobs | Inspect and control jobs |
| debug | Breakpoints, step, continue, variables, evaluation and stack |
| storage | Drives, volumes, filesystem status and usage |
| network | Configuration and diagnostics |
| process | Inspect and manage tasks |
| config | System and app settings |
| archive | Explore and extract archives |
| database | Persistent structured data |
| gui | Prototype controls and handle events |
| env | Profiles and environment settings |
| history | Find and manage earlier commands |
| hex | Inspect and edit binary data |

The [SAC shell syntax](../terminal.md#make-a-sac-subshell) uses each command signature for help and argument validation. Built-in math, data, jobs, archive, network and process prompts support `enter NAME`. The remaining entries above are proposals.

```text
shell inventory
    command add(name, quantity: int)
        system echo "Received $quantity of $name"
    end
end
```

## Discoverability and interaction

Generate help, parameter hints, completion and validation from the same command description. Include argument types, defaults, input, output, failure cases and working examples. Keep help off the screen until requested.

Tab accepts a unique suggestion or opens alternatives. Arrows select, Enter accepts and Escape dismisses. Ctrl+R searches history. Ctrl+Enter opens or runs a draft. Ctrl+C interrupts running work. Ctrl+Z suspends running work and undoes an edit in editing contexts. Ctrl+Y redoes an edit. Ctrl+L clears the display.

Use `^ | tables view` to explore a retained table with the keyboard, sort, filter, select, copy and export. Escape restores the transcript.
