# SAC 2.0 language specification

This draft describes the target language. The [decision log](decisions.md) separates settled behaviour from proposed spelling. The [current guide](../terminal.md) covers the existing interpreter.

## Shell and expression contexts

```text
let fruit = "apple"
let price: int = 4
let count = 2
let total = price * count
system echo "$fruit costs ${total} credits"
files read "shopping list.txt" | text match match=$fruit
```

- In a shell command, bare words are literal arguments. Use `$name` for a value and `${expression}` for a calculation. An unquoted standalone `$name` preserves a collection reference in list and dictionary commands, `string join`, `tables show`, `tables schema`, `tables drop` and `rows join table=$name`. List append and insert also preserve the type of an incoming `$item`. Quoted interpolation produces text. Commands expecting separate values still expand unquoted lists. Use bare names after `->`, for new bindings and inside expressions.
- In code, an identifier resolves to a binding. Quote string literals. `let fruit = apple` requires an existing `apple` binding. `if $price > 2` should point to the dollar sign and suggest `if price > 2`.
- `$(command)` captures one pipeline inside a running SAC expression. It supports numbers, text and lists. Use a named `->` capture for tables. It is distinct from a dollar-prefixed variable. `files here -> directory` captures at command level.
- Parse `>` as comparison in `if price > 2` and as redirection in `files read a.txt > b.txt`. Pipes inside quotes remain literal. Never reparse expanded text as shell syntax.
- Retain `^`, `^N` and `^^` at the start of a command for previous output, earlier output and retained history. Inside a mathematical expression `^` means exponentiation.

## Bindings and expressions

Use `let` for dynamic bindings and `let score: int = 0` for a checked binding. Proposed `const` values reject reassignment. Support lexical scope, indexing, property access and compound assignment such as `score += 1`.

Proposed precedence from tightest to loosest is calls and indexing, powers, unary signs, multiplication and division, addition and subtraction, comparisons, logical negation, `and`, then `or`. Powers associate to the right. Short-circuit boolean operators skip the unused operand. Test `-2^2`, `2^3^2` and parenthesised negatives explicitly.

| Value group | Examples |
| --- | --- |
| Primitive | `42`, `2.5`, `true`, `"apple"`, `null` |
| Collection | `[1, 2, 3]`, `{name: "apple", price: 4}`, typed tables |
| Callable | Named functions and `{x => x^2}` |

Keep lists distinct from matrices. Prefer existing one-based list indexing for migration. Finalise numeric coercion, indexing bounds and mutation rules with tests before freezing the grammar.

## Control flow and functions

```text
fn largeFiles(minimum: int = 1024)
    for file in stdin
        if file.bytes >= minimum
            yield file
        end
    end
end

files list /Documents | largeFiles 4096 -> largest
```

Use `if`, `else if`, `else`, `while`, numeric and collection `for`, `break`, `continue` and `end`. Add `switch`, `case` and `default`. Support optional parameter and return annotations, multiple returns and lexical locals.

```text
fn double(value: int) -> int
    return value * 2
end

let a = double(7)
double 7 -> b
```

Both forms should produce 14. Shell arguments are bound using the declared parameters. `return` ends execution. `yield` emits one item and suspends until the consumer asks for more. `stdin` is the incoming stream, separate from positional arguments.

Preserve namespaced libraries, relative includes, cycle detection and source diagnostics. Expression calls use `geo:area(5)` after `include "./geometry.sac" as geo`. Existing GUI commands keep shell syntax.

```text
include gui
gui:window win 120 160 360 180 "Counter"
gui:label label $win 16 16 "Count: 0"
gui:button button $win 52 16 120 32 "Increment"
let count = 0
while true
    gui:wait $win -> event
    if event == "close"
        break
    end
    if event == "click:$button"
        count += 1
        gui:set $label "Count: $count"
    end
end
```

## Pipelines and capture

| Producer | Capture with `->` |
| --- | --- |
| `math sum` | One number |
| `math convert` | Number for decimal and physical units, string for binary, octal and hex |
| `stream inspect` | Dictionary of total and per-type counts, including zeros |
| `stream batch`, `stream flatten`, `stream distinct` | List of emitted items, preserving nested types |
| `archive list`, `archive inspect`, `archive extract` | Table of members, one summary row, or a destination and status table |
| `string split` | List of strings including empty fields |
| `string length` | Integer byte count |
| `string starts`, `string ends`, `string contains` | Boolean |
| Other `string` actions | String |
| `lists show`, `append`, `insert`, `remove`, `reverse`, `sort`, `slice` | List of typed items. Numbered lists supply string items. |
| `dict keys`, `dict values` | List in key insertion order |
| `dict lookup` | Stored value, including null or a nested collection |
| `dict merge`, `dict remove` | New dictionary |
| `rows compute` | Table with one new scalar column. A temporary `row` binding shadows any variable of the same name only during evaluation. |
| `rows schema`, `tables schema` | Table with text fields `name` and `type` plus numeric `values` and `nulls` counts |
| `rows transpose` | Table with `column` and one typed field per input row, up to seven |
| `rows rename` | Table with one new column label and unchanged cell values |
| `rows join` | Table containing the left columns and right non-key columns. Missing right fields in a left join are typed nulls. |
| `rows filter`, `rows distinct`, `rows sort`, `rows take` | Table with original columns and cell types, even when empty |
| `rows group`, `rows aggregate` | Table with grouping keys and numeric summary columns |
| `files copy-to` in preview mode | Table with Source and Destination columns |
| `files find` | List of full paths, or a table with `view=table` |
| `rows json`, `rows csv` | One string within the capture budget |
| `files here`, `files read` | One string within the capture budget |
| `text match` over text | List of matching lines, including an empty list |
| `files list`, table filters | Table with columns even when empty |
| General generator | List unless declared as a table stream |

The current typed path supports `stream from`, `stream lines`, `stream range` and `stream generate`. A generator emits one value per `yield`. The [terminal guide](../terminal.md#typed-streams) lists supported transformations, numeric reductions and the bounded capture rules. A function stage consumes the upstream cursor with `for item in stdin` and emits typed values with `yield`. A direct `files list` source supplies records with string fields `type` and `name` and numeric `bytes` (zero for directories). A direct `files read` source supplies lines. Functions can be chained after a source or generator and may start nested pipelines. Each loop requests one item at a time. A producer resumes after its last `yield` when the consumer requests another item. Returning ends that input. An early stop releases suspended stages and runs their deferred commands.

Ordinary shell pipes leave warnings and errors out of the result. Use `2>` or `2>>` to create or append a diagnostic log. In a shell text pipeline, `|&` lets the next stage inspect diagnostics as text. The original failure status survives a successful consumer. A typed SAC stream can log an escaping error with its source line. The [diagnostic examples](../terminal.md#keep-diagnostics-separate) cover recovery and capture behavior.

A command can stream chunks while declaring a scalar capture shape. Explicit capture materialises the result within budget. Publish it only after success. An exhausted stream is different from a failed one.

## Failure and task behaviour

An unhandled failure ends the script. `try`, `catch`, `finally`, `throw`, `assert`, `defer` and shell recovery with `||` provide explicit handling. Include error code, message, source span, command, available path, status and call stack. A normal empty search is successful.

Use `async scale(7) -> work` to schedule a regular function. The call site chooses concurrency. Collect a typed result with `await work -> result` or collect a list in argument order with `await all(first, second) -> results`. Tasks are named within one run and consumed by awaiting them. The current scheduler permits two outstanding children per parent and disallows nested task creation. See [task examples and restrictions](../terminal.md#run-sac-functions-concurrently).

## Migration cases

| Older script | Target |
| --- | --- |
| `let fruit = apple` for literal text | `let fruit = "apple"` |
| `let y = $x` | `let y = x` |
| `if "$event" == "close"` | `if event == "close"` |
| `fn double value` | `fn double(value)` |
| `call double 7 -> result` | `let result = double(7)` |
| `numbers sum 2 3` | `math sum 2 3` |
| `system echo $x` | Unchanged |

Inventory positional script arguments, percent-delimited runtime values, list suffixes and existing assignment commands before changing them. Removing dollar references in expressions does not decide the fate of every other legacy feature.


## Session exports

`export name` marks a global binding for inheritance by newly launched SAC files. `unexport name` removes that mark. Children receive a typed copy, and updates stay local. Export flags expire with the binding. Use the [startup profile](../terminal.md#startup-profile-and-exported-variables) to recreate them. Inline background work keeps its existing snapshot of the launching prompt.

## Interactive shell declarations

A top-level `shell name` block suspends a foreground run for interactive dispatch. A nested shell is available as a command of its parent. A `command name(parameters)` block uses typed function arguments and defaults, with its own local frame and access to script globals. The command name is local to its shell. The reserved controls are `help` and `quit`. The [terminal guide](../terminal.md#make-a-sac-subshell) covers interaction and limits.
