# SAC 2.0 progress tracker

Implementation is underway. The first build covers the expression engine and parts of functions, capture and mathematics. The boxes track the proposed overhaul even where the current terminal already supplies part of a feature.

Read the [master plan](master-plan.md), [decisions](decisions.md) and [architecture](architecture.md) before resuming. Use the evidence below to identify gaps. Keep the [terminal guide](../terminal.md) aligned with working examples.

## Milestone checklist

| Done | Milestone | Minimum demonstration |
| --- | --- | --- |
| [ ] | 1. Language engine | Evaluate `(5 + 3) * 2` as 16. Reject unknown names and old dollar syntax in expressions. Keep `system echo $x` working. |
| [ ] | 2. Functions and values | Compare both call styles, check typed arguments, nested imports, cleanup and unhandled failure before a destructive next command. |
| [ ] | 3. Streams | Test zero, one and many results, table schemas, unchanged failed captures, chunk boundaries and early termination on a large file. |
| [ ] | 4. Scientific math | Pipe the average of 2 and 3 into sum and get 2.5. Check near-limit integers, decimal precision, angle units and invalid domains. |
| Deferred | 5. Advanced math and computer algebra | Skip for the current release. Continue with milestone 6 after scientific math. |
| [ ] | 6. Command families | Repeat all eight fruit exercises. Expect five lines, two apple matches, four distinct rows and total 20. Test protected batch destinations. |
| [x] | 7. Jobs | Pause, resume, cancel, detach and reconnect. Close a terminal with attached and detached jobs. Interrupt a long calculation. |
| [ ] | 8. Persistence | Restart and reboot. Restore profiles, saved settings and history. Confirm ordinary bindings and tables expire. |
| [x] | 9. Subshells | Create an inventory shell. Check help, completion, command visibility, history and return to the parent prompt. |
| [x] | 10. Editors and grid | Check multiline recall, Tab, selection, undo, syntax errors, resizing, table navigation and path completion latency. |
| [x] | 11. Integration | Migrate bundled examples, check docs, cross-build ARM64, boot and exercise inline and saved GUI scripts. Record any deployment separately. |

## Baseline and test entry points

- [Host test driver](../../tools/test_terminal_tools.cjs) — run `node tools/test_terminal_tools.cjs` and record the actual result before runtime changes.
- [Shell tests](../../tools/terminal_shell_tests.c) — extend parser, pipeline, math, job, import and GUI coverage.
- [Terminal app tests](../../tools/terminal_apps_tests.cpp) — exercise Dite and full-screen behaviour.
- [Terminal guide](../terminal.md) — reuse the fruit dataset and help walkthrough.
- [GUI playground](../../OS/System/Programs/gui_playground.sac) — check click, close, fullscreen, restore, styles, screens and Ctrl+C cleanup.
- [Build script](../../build.ps1) — record toolchain, architecture and output artifact. A successful build alone does not verify a boot.

## Evidence log

### 2026-12-27 | Working tree based on 13480754

- Baseline `node tools/test_terminal_tools.cjs` passed shell and app checks before stopping at the missing host import `ui_theme_key`. A host-only stub restored all four suites.
- After integration, `node tools/test_terminal_tools.cjs` passed shell, app, save and input checks. Added cases cover expression precedence, interpolation, malformed syntax, type and constant enforcement, lexical scope, both call styles, default arguments, error recovery and stack traces.
- Captures passed with zero, one and multiple results, an empty table, a failed replacement, the five-line fruit data and a streamed 300,001-line count. The calculator passed nested math, domain failure, trig, decimal pipelines, mode help, completion and exit.
- `.\build.ps1 -ProjectRoot . -ArmOnly -KernelOnly -KernelAa64Out build\sac2-aa64.elf` linked the working tree. This includes pre-existing local edits. No USB deployment was attempted.
- Regression checks cover indented error columns, nested switches, recovering after missing arguments, structured catch data, list expansion, quoted option-like data, multiple returns, nested map/filter lambdas and `text field field=2 delim=space < /projects/data.txt | math sum` returning 20. All four host suites passed and the ARM64 kernel linked again.
- The standard kernel hit a data abort before the desktop in QEMU. A separate test-only build skipped physical I2C HID initialization. It reached the desktop but did not respond to simulated keyboard input. A test-only call to `Terminal::SubmitInput` exercised the prompt on ARM64 and displayed 16 for `(5 + 3) * 2` and 2.5 for `average 2 3` in math mode. The production build retains physical I2C initialization and has no input hook.
- The same isolated configuration ran [sac2_example.sac](../../OS/System/Programs/sac2_example.sac) from the test volume as `system run /smoke.sac`. It printed `SAC2 passed: 14 and 4` and returned to the prompt. The example asserts bounds on a mapped and filtered list and captures the sum of the five fruit quantities. The saved script test used the latest kernel objects with test-only input changes. Physical keyboard interaction and a hardware boot remain unverified.

### Nested calls, cleanup and command substitution

- All four host suites passed with new shell checks 196 through 208. The ARM64 kernel linked again. Cases include nested calls, recursion, input suspension without repeated output, mutation of a global between operand reads, catch recovery, qualified calls, skipping an unused command and capturing a streamed sum. The failure tests preserve the original assignment target.
- A 64 KiB per-run buffer stores expression operands between cooperative steps. Catch records include total depth and up to four function names. Tests cover deferred shell commands on return, error, cancelled input and failed cleanup. The active terminal and background job paths call the same cancellation routine.
- Directory filtering into a capture retains its schema, including zero rows. Plain view returns names. Sequential table iteration uses a cached offset, with tests for backward and forward reads.
- An isolated ARM64 QEMU rerun of the updated example printed `SAC2 passed: 14 and 4`, followed by `Cleanup complete`, and returned to the prompt. This exercised a nested call, `$(math sum $scores)`, and script-exit cleanup. As before, the test image skipped physical I2C initialization and used a test-only submission hook. Ctrl+C and window close were not tested on hardware.

### Cooperative typed streams

- Added [typed stream execution](../../kernel/shell/dihos_value_stream.inc) for lists, tables, ranges, file lines and SAC generators. Actions include map, filter, take, skip, field extraction, reduce, collect, count and numeric reductions. Direct capture and command substitution publish only complete results.
- Host checks 209 through 223 cover early termination of an infinite generator, input suspension, empty and single-item capture, structured items, failed and oversized captures, typed reductions, help and completion. The large-file fixture checks a line split across a 4 KiB boundary, stops after two reads and verifies close on early termination, failure and cancellation. All four host suites passed and the ARM64 kernel linked.

- Host checks 224 through 232 cover create and append, rollback after partial writes, self-redirection and protected paths, replay selectors, typed retained table cells and mixed history. All host suites passed and ARM64 linked after these changes.
- The isolated QEMU example run displayed `Fruit total: 20`, `Streams: 81 and 120`, `SAC2 passed: 14 and 4` and `Cleanup complete`. The staged copy included a five-line fruit file check in addition to the example in the repository. This run used the test-only I2C and terminal submission changes described above.
- On the final isolated ARM64 boot, the terminal listed the volume root and ran `^ stream filter {row => row.type == "File"} | stream count -> found` against scrollback. The next prompt printed `Found 2 files`, matching two files and two directories on the test volume. Redirection rollback was verified in host tests only.
- Host checks 233 through 243 cover nested generators, input suspension, recovery, cancellation, typed directory rows, a bounded range consumer, imported stages, loop control and the five-line fruit total. All four terminal host suites passed and the ARM64 kernel linked.
- The example program now checks that a user-defined stage selects scores of at least four and sums them to 15.
- A subsequent isolated ARM64 QEMU run displayed `Selected total: 15`, `Fruit total: 20, files: 2` and `Cleanup complete`, then returned to the prompt. The staged example passed file fields and directory records through a SAC function. This used the same test-only I2C bypass and automatic submission. Physical keyboard input and stock hardware boot remain unverified.
- Host checks 244 through 249 cover repeated function stages with separate arguments, early termination of an infinite generator, cancellation with a suspended file reader, producer failure caught by the consumer, and a second loop continuing an input cursor inside command substitution. The four host suites passed, the ARM64 kernel linked, and a separate ARM64 compile with `-Wall -Wextra` reported no warnings.
- In isolated QEMU, the example chained `counting(0)` into `atLeast 1` and produced 120. Two consecutive calls to the same pass-through function preserved both the fruit total of 20 and the directory count of 2. The terminal printed `Cleanup complete` and returned to the prompt. This used the test-only I2C and submission hooks.
- The original intermediate SAC stage used 198 pages (792 KiB) on ARM64. A compact continuation now starts at six pages (24 KiB), including its stream. It stores only live variables, loops and deferred commands and grows in pages as needed. Host check 250 exercises growth and cleanup. The four suites and ARM64 cross-build passed after the change. The isolated QEMU rerun reproduced the same totals and returned to the prompt.

### Diagnostic output and revised math scope

- Host checks 251 through 263 cover diagnostic file creation and append, literal operators, protected and conflicting paths, skipped commands, merged diagnostics and failure status, typed capture preservation, source locations and cancellation. All four host suites passed and ARM64 linked.
- The isolated ARM64 QEMU run printed `count: 1`, `recovered`, `2> is literal` and `Cleanup complete` before returning to the prompt. This exercised `|&` with `||` and quoting using the test-only I2C bypass and automatic submission hook. File diagnostics were verified on the host only.
- Scientific calculation and existing data analysis remain in scope. The user deferred advanced math and computer algebra. Keep milestone numbers stable and move from M4 to M6.

### Scientific calculator

- Host checks 264 through 272 cover trig quadrants and degree units, logarithms, fractional powers, signed odd roots, hyperbolic functions, conversions, invalid domains, help and completion, piped operands, and small values captured in scientific notation. The four host suites passed and ARM64 linked.
- The isolated ARM64 QEMU run displayed `Angle 135, root -3, speed 20` and `Scaled 25`, ran cleanup and returned to the prompt. It used the same test-only physical I2C bypass and automatic submission.

### Base conversions and structured data

- Checks 273–276 cover the four supported bases, command pipelines, the calculator prompt, SAC expressions, typed capture, limits and invalid digits. Checks 277–285 cover JSON escaping and numeric cells, replay and directory export, empty tables, quoted CSV, preserving an existing table on import failure and a fruit total of 20 via both typed and text pipelines. All four host suites passed and ARM64 linked.
- Isolated ARM64 QEMU displayed `Bases FF 255`, `CSV total 20`, `[{"fruit":"orange","qty":7}]` and `Cleanup complete`, then returned to the prompt. The staged script used inline CSV with the test-only I2C bypass and automated command submission. No physical device was tested.
- CSV import uses the existing 512-byte table records, eight-column limit and bounded replay buffer. JSON output is an array of objects. Larger streaming imports and broader M6 file operations remain open.

### JSON input and recursive file search

- Host checks 286 through 293 cover JSON scalar types, column reordering, projections, strict parsing, UTF-8 escapes, SAC values, empty arrays with specified columns and preservation on failed replacement. The isolated ARM64 QEMU run printed `JSON total 20` and `[{"id":"007","ok":true,"x":null}]` before returning to the prompt. It used the test-only I2C bypass and automatic script submission.
- Host checks 294 through 299 cover basename and relative patterns, depth and kind filters, structured and empty results, typed capture and directory cleanup. An instrumented three-directory fixture opened and closed three directory handles. Both traversal commands now use an explicit stack and use directory entry metadata to skip file probes. All four host suites passed and the ARM64 kernel linked.
- The final isolated ARM64 QEMU run captured `["/smoke.sac"]` and projected `[{"Name":"fruits.txt","Depth":1}]` from a search table. It returned to the prompt after cleanup. The same test-only hooks were used.
### Milestone 6 checkpoint — table summaries and batch copy

- `rows group` counts by typed keys. `rows aggregate` reports count, sum, average, min and max with optional grouping. Host checks 300 through 306 cover fruit totals, typed capture, JSON and CSV output, directory metadata, invalid input, empty tables and memory cleanup.
- `files copy-to` previews a table by default. Applying rechecks the full batch, including protected paths, and creates files exclusively. Host checks 307 through 315 use a mock filesystem for missing sources, duplicate and existing names, protection, byte comparisons, a destination appearing after preflight, empty results and typed preview capture.
- All four terminal host suites passed. The ARM64 kernel linked. An isolated ARM64 QEMU boot with the test-only I2C bypass and automatic script submission showed apple 8, banana 5, orange 7, total 20 and a preview from /fruits.txt to /OS/fruits.txt. The script returned to the prompt. Actual batch writes were tested only in the host fixture.
- Traversal and copying are synchronous. Wildcards apply only to searches. Destructive batch actions, cooperative cancellation and physical storage latency measurements remain open.

### Milestone 6 checkpoint — typed table queries

- Added `rows filter` and `rows distinct`. Extended `rows sort` and `rows take` to replayed tables including aggregates, projections and imports. Kept the existing direct directory path. Updated help, data prompt completion and the terminal guide.
- All four terminal host suites passed. Checks 316–325 cover stable numeric and text ordering, distinct keys, multiple types, filters, invalid arguments, empty schemas, typed captures, directory data, workspace release and completion. The ARM64 kernel linked.
- Isolated ARM64 QEMU with the test-only I2C bypass and automatic script submission showed ranked totals of apple 8 and orange 7. Filtering quantities ≥4 and removing duplicates returned apple 4 and orange 7. Cleanup finished and the terminal returned to its prompt.
- Queries operate on one buffered table. Sort accepts one column and distinct stores at most 4,096 keys. Physical hardware performance remains unverified.

### Milestone 6 checkpoint — table joins and column names

- Added `rows rename` and `rows join` with inner and left joins on a single key. Saved rows are indexed in memory. Matches preserve both source orders and cell types. The final pipeline stage now releases unused replay storage before allocating workspace.
- All four host suites passed. Checks 326–336 cover duplicate matches, unmatched rows, null and mixed-type keys, empty tables, SAC capture, directory rows, invalid schemas, completion and cleanup. A direct join after projection exhausted the five-slot fixture before the replay fix and now passes with the same limit.
- The ARM64 kernel linked. Isolated QEMU with test-only I2C bypass and automatic script submission showed apple prices 10 and 11 in order, banana price null and orange price 5. The script verified the renamed units column, cleaned up and returned to the prompt.
- Joins are buffered and synchronous. Eight columns, 512 bytes per record and 2 MiB per result remain the limits. Large joins on hardware are untested.

### Milestone 6 checkpoint — calculated columns, schema and transpose

- Added `rows compute` with a temporary SAC row binding, `rows schema`, `tables schema` and `rows transpose`. Updated completion, command help and the terminal guide. Released input replay storage before copying a completed table into the session.
- All four host suites passed. Checks 337–349 cover typed results, SAC variables and math, mixed and missing cells, empty inputs, seven-row transpose limit, failed calculations, retained input, data mode, completion and cleanup. The multiple-capture test passed under the original five-slot memory limit.
- The ARM64 kernel linked. Isolated QEMU with the test-only I2C bypass and automatic script submission verified the calculated column type and count, then displayed transposed totals 80, 88 and 35 before cleanup and prompt return.
- These operations are buffered and synchronous. Computed cells accept scalar expressions without user calls or command substitution. Empty inputs get syntax checks only. Large-table performance on physical hardware remains untested.

### Milestone 6 checkpoint — strings, lists and dictionaries

- Added 13 string operations, six list transformations and five dictionary operations. Captures and command substitution can now carry packed SAC values directly. Display and ordinary text pipes emit one line per list item. Existing numbered lists are readable and typed lists work with show and drop.
- All four host terminal suites passed. Checks 350–358 cover empty split fields, literal delimiters, typed predicates and length, nested collections, sorting, list edits, command substitution, dictionary merge ordering, numbered lists, help and completion. The ARM64 kernel linked.
- Isolated QEMU with automatic script submission and the test-only I2C bypass printed `apple, banana, pear` and `apple banana pear 10` after checking a dictionary merge and typed insertion. Cleanup finished and the prompt returned.
- Case conversion is ASCII. Slices, padding and lengths use bytes. SAC values including packed collection metadata remain limited to 2 KiB. Full typed transport between ordinary pipe stages remains open.

### Milestone 6 checkpoint — typed collection references

- Standalone unquoted `$name` arguments now resolve by binding in collection positions, including `string join`, both sides of dictionary merges, saved tables and join options. List insertion and append preserve typed items. The main prompt filters collection completion by expected type. Existing bare names and ordinary list expansion remain supported.
- All four terminal host suites passed. Checks 359–371 cover references in scripts, prompt expansion, command substitution, typed and quoted items, numbered and empty lists, wrong-type errors, saved tables, mode commands, completion and memory cleanup. ARM64 cross-build succeeded.
- The isolated QEMU boot with test-only I2C bypass and automatic submission displayed `Typed apple, banana, pear price 5 total 203` after running typed references and assertions. Cleanup returned to the prompt.
- This applies to direct named arguments. General expression results and typed values between arbitrary shell pipeline stages remain separate work. Physical hardware and interactive key presses were not tested.

### Milestone 6 checkpoint — stateful streams and tar archives

- Added `stream distinct`, `stream batch N`, `stream flatten` and `stream inspect`. Stateful stages release their workspaces on completion, failure and cancellation. A take stops upstream work while downstream batches finish. Added `archive create`, `archive list`, `archive inspect` and preview-first `archive extract` for flat uncompressed ustar archives.
- All four terminal host suites passed. Checks 372–392 cover mixed values, empty and partial batches, nested stages, generators, early stopping, cancellation, memory limits, archive content round trips, protection, collisions, invalid headers, truncation, traversal names with valid checksums and trailing data. Python tarfile independently read both DihOS-created members and verified their bytes.
- The ARM64 kernel linked. An isolated QEMU boot with automatic script submission and test-only I2C bypass counted three distinct fruits, read a Python-created archive containing 6-byte and 768-byte files, verified the 774-byte total and previewed both extraction targets. Cleanup returned to the prompt. Writes were exercised in the host filesystem fixture only.

### Milestone 6 checkpoint — directory archives, gzip and the archive prompt

- Archive creation includes directory trees and empty directories. Extraction infers missing parents, previews by default and refuses existing top-level names. The archive prompt remembers the selected path and has separate history, help and completion.
- All four host terminal suites passed. Checks 393–400 cover directory and gzip round trips, preview and writes to a mock filesystem, a damaged checksum, multiple compression blocks, prompt commands, completion and cleanup. Python independently read the generated gzip tar, checked its empty directory and compared file contents.
- The ARM64 kernel linked. In isolated QEMU with automatic script submission and the test-only I2C bypass, DihOS inspected a Python-created gzip tar with one 32,000-byte file, listed the empty folder and both inferred parents, and previewed all four entries. Cleanup returned to the prompt.
- Gzip archives are limited to 32 MiB expanded, including tar metadata. Operations are synchronous. Interactive key handling, extraction writes on the guest, physical storage and large-file latency remain unverified.

### Milestone 7 checkpoint — job ownership and suspension

- SAC scripts and file copies now have terminal ownership, pause, resume, detach and attach controls. Detached jobs keep their runtime and output across terminal closure until cleared or reattached. Closing a session releases its jobs and cancels unfinished work. Minimizing skips job cleanup. Leaving the input prompt with `:detach` leaves ownership unchanged.
- All four host suites passed. Checks 401–409 exercise two sessions, ownership conflicts, completion, paused jobs surviving clear, detached jobs surviving close, waiting input, reattachment, cancellation, temporary copy cleanup and runner release. The ARM64 kernel and a separate ARM64 System Monitor SACX package built.
- Isolated ARM64 QEMU with test-only I2C bypass and automatic command submission started two scripts, paused and detached one, hid and reopened the terminal, then verified that only the paused job remained. Resuming and attaching accepted input and printed `after ready`. The final screen showed `Close check passed` and the main prompt.
- Cooperative suspension takes effect between scheduler steps. Long individual commands can still block. Background pipelines, waiting, foreground transfer, interrupting long calculations and replacing the script instruction ceiling remain open. Physical hardware and manual window controls are untested.

### Milestone 7 checkpoint — foreground control, waits and background pipelines

- A separate trailing `&` at the main prompt starts a single-line job or saved SAC file. Inline work snapshots SAC variables and the working directory. The jobs prompt supports `foreground ID`, `background [ID]`, `:background` at input and `wait ID`. Ctrl+C interrupts a quiet wait without stopping its job and cancels foreground work. The stop command remains `cancel`.
- All four host suites passed. Checks 410–424 cover completion, foreground input and output, completed waits, paused and resumed jobs, interruption, copy cleanup, quoted ampersands, a sum of 78, a billion-item stream interrupted after one scheduler update and saved script launch. The ARM64 kernel linked.
- Isolated ARM64 QEMU with automatic command submission and test-only I2C bypass interrupted a wait, paused and resumed the billion-item sum, cancelled it through the interrupt handler, answered a script question and completed a second stream. The screen showed `Job control passed`, status 0 and the jobs prompt.
- The QEMU test invoked the interrupt handler directly. Physical Ctrl+C and hardware latency remain untested. Jobs still use bounded script slots and the instruction ceiling. Long synchronous commands, script-level async tasks and waits, and restart remain open.

### Milestone 7 checkpoint — async calls, restart and scheduled execution

- Added `async function(args) -> name`, `await name` and ordered `await all(a, b)` for ordinary functions. Each run owns up to two tasks with separate bindings, session and cleanup. The jobs prompt supports `info ID` and `restart ID` for scripts and pipelines. Restart replaces the job record after successful load. Copies support inspection only.
- Scheduled runs and streams keep a 64-bit step count without a lifetime ceiling. Buffered synchronous runs retain an 80,000-step guard. A synchronous command can still delay the next scheduler tick. Each child requires a full runner allocation. Nested spawning, interactive child input and child windows are unsupported.
- All four host suites passed. Checks 425–445 include script and pipeline restarts, typed arguments and defaults, ordered results, child errors, parent failure and cancellation, input rejection, binding isolation, completion, the buffered guard and cancellation after 80,640 loop steps. The ARM64 kernel and Dite package built.
- Two isolated ARM64 QEMU boots with automatic submission and test-only I2C bypass ran a saved script as a background job, checked ordered results 20 and 6, then collected 18 and repeated the run with `restart 1`. The second test also used a timed wait in the function. Both displayed `Async passed 18` and `Restart passed`. Physical keyboard and hardware timing remain unverified.

### Milestone 8 checkpoint — primary terminal sessions

- The main terminal saves up to 64 entries per prompt, including multiline drafts, after an idle interval or on close. Alternating, checksummed history and settings records live in `/Documents/Terminal`. `terminal save` commits prompt, command search directory, profile and history preferences. History collection skips common credential options. It remains plaintext.
- Added opt-in `profile.sac` startup, prompt function and import declarations, and `export` and `unexport` for saved scripts. Restart preserves exported values and search settings. Closing clears the prompt environment and named tables. Minimizing preserves the session.
- All four host suites passed. Shell checks 446–458 exercise prompts, help, extra command lookup, history filtering, typed exports and job restarts. Save checks 28–38 cover missing folders, alternating copies, corrupt data, failed sync, read-only storage, history record validation and filename collisions. The ARM64 kernel linked.
- Three isolated QEMU checks used automatic submissions and the test I2C bypass. Closing and reopening restored the prompt, profile and multiline source and discarded a temporary variable. A fresh boot with seeded history and a truncated newer settings file recovered the older copy, rejected a throwing profile and accepted another command. A working profile produced 42 from a function and a child inherited 21.
- QEMU used disposable disk snapshots. A reboot reading back the guest's own writes on persistent storage and a live named-table expiry check remain open. The profile declaration buffer holds 64 KiB. One extra command directory is supported. The fresh-directory creation adjustment was host-tested and cross-built after the boot checks.

### Milestone 9 checkpoint — nested tools and SAC shells

- Added [inventory.sac](../../OS/System/Programs/inventory.sac) and [local command dispatch](../../kernel/shell/dihos_script_prompts.inc). Reaching a shell declaration suspends the foreground runner. Commands use SAC function frames, signatures, defaults and global bindings. Nested prompts scope command names, help, history and completion. Terminal and Dite recognize both new block keywords.
- Built-in prompts support `enter NAME` and return one level on `quit` or Ctrl+D. Network and process prompts use the existing command registry and exclude developer actions. Parent rows, selected archive and watch state survive nesting. Normal close frees the whole stack.
- All four host suites passed. Checks 459–471 exercise quiet entry, defaults and type errors, quoted names, invalid declarations, contextual help, completion, command isolation, input questions, local recall, nesting, preserved table state and cleanup. The ARM64 kernel and Dite package built.
- Isolated ARM64 QEMU with automatic submissions and a test-only I2C bypass entered data, network and process, then returned to the main prompt. A copy of the inventory example at `/inventory.sac` accepted two deliveries, displayed 5 units and 2 deliveries, and returned through both prompts. The check verified the completion suffix and parent history count.
- Custom prompts require foreground execution and have run-local history. Up to eight shell declarations share the script command budget. Manual keyboard shortcuts and hardware were not tested. Debugging, storage and the other proposed management prompts remain follow-up work.

### Milestone 10 checkpoint — draft editing and multiline pipelines

- Dite and inline drafts share a bounded [undo history](../../kernel/include/shell/sac_edit_history.hpp). Undo and redo restore the selection and caret. Collapsing the draft preserves edits. A new draft, recall or successful submission resets the journal.
- A trailing pipe or merged diagnostic pipe continues onto the next line in drafts, saved scripts and imported functions. Both editors indent the first continuation. The loader retains physical row numbers and enforces the 2,047-byte joined command limit.
- All four host suites passed, including shell checks 472–478 for CRLF, multiple stages, missing stages, quoting, merged errors, overflow and imported functions. Editor checks cover smart newline, selection restoration, branching history and repeated indentation. The ARM64 kernel and Dite package built.
- An isolated ARM64 QEMU snapshot with the test-only I2C bypass injected Enter, Ctrl+Z, Ctrl+Y and Ctrl+Enter after focus initialization. The draft passed its indentation and replay checks, displayed three numbered lines, printed 21 and returned to the prompt. Physical keyboard input and a live Dite session remain unverified.
- M10 remains open for navigable completion, signature hints, inline diagnostics, folding, table interaction and live resize, history and path latency checks.

### Milestone 10 checkpoint — keyboard navigation and editor feedback

- F2 filters public command names by prefix at the main prompt and in drafts. The picker shows command usage and inserts the selection. Direct local function calls support F2 declaration hints in both editors. The [shared editor helpers](../../kernel/include/shell/sac_editor_view.hpp) check double quotes and expression brackets, and match nested blocks for F6 folding.
- F3 snapshots up to 512 rows from the latest populated table. The grid supports filtering, paging, horizontal scrolling and copying tab-separated cells. Structured rows use the original records even when a narrow window displays one field per line.
- All four host suites passed. Dite checks 44–50 exercise CRLF nesting, folding, movement, hints and incomplete expressions. Terminal checks 44–45 exercise a multi-line row, column widths and filtering. Existing checks cover Tab, selection, undo and path hints with a simulated clock. Holding Backspace issued no path requests. After the 120 ms delay, 32 identical redraws shared one request. ARM64 kernel and Dite package builds passed.
- Isolated ARM64 QEMU with a test-only I2C bypass and injected key events passed table navigation and clipboard copy, draft command insertion, navigation over a fold, local hints, multiline history recall and fullscreen resize followed by restoration. The resize check sampled after the window animation.
- One fold per buffer is supported. Hints cover direct calls in the same document. Diagnostics are local syntax checks. Physical keyboard testing, actual storage latency and launching and returning from the rebuilt Dite package on hardware remain for integration.

### Milestone 11 checkpoint — integration and SAC Bench v1

- Added the [practice route and USB checklist](integration.md), [hardware benchmark](../../OS/System/Programs/sac_bench.sac) and monotonic `%milliseconds%` runtime value. The USB deployment list now includes the inventory, benchmark and SAC 2 examples. The guessing exercise uses a loop and handles invalid input. The packaged filesystem test refuses to reuse an existing test directory. The remaining old statistics names in the guides explain migration.
- The loader resets metadata and initializes active slots on demand. Validation indexes line kinds. Branches follow validated scope links and async tasks copy the index. Compute-only foreground work has a ceiling of 192 steps per frame with the existing 2 ms deadline checked after each step. Visible output retains a 24-step batch limit once output starts. A slow individual command can exceed the deadline.
- Four host suites passed, including checks 479–485 for nonzero runner storage, reuse after invalid source, branch chains, binding isolation and the bundled input exercise. The ARM64 release kernel linked. The WASM runner occupies 48,017,680 bytes. Avoiding bulk clears reduces work but retains the reserved storage.
- Alternating host comparison using `node tools/test_terminal_tools.cjs --bench --compare build/sac_bench_before.wasm`. Both modules used the same workload and clock support. Times include shell initialization, load and execution. Three warmups, median of nine, lower is faster.

| Host WASM workload | Before (ms) | After (ms) |
| --- | ---: | ---: |
| One assertion | 28.468 | 2.722 |
| 3,000 branch iterations | 48.572 | 17.737 |
| 500 calls | 33.322 | 6.278 |
| 10,000-item sum | 28.141 | 2.895 |
| Full device script | 51.667 | 20.497 |
| Bundled SAC 2 example | 27.455 | 3.120 |

- Clean ARM64 QEMU snapshots used a test-only I2C bypass and automated submissions. The saved GUI playground handled an injected close event. An inline GUI reached wait and released its window on runner cancellation. The bundled SAC 2 example, temporary filesystem suite and benchmark passed. The last virtual run reported 243 ms for branches, 67 ms for calls and 4 ms for the stream. These include scheduling, unlike the host measurements.
- The reduced boot image lacks optional wallpaper and cursor assets. Hardware timing, actual Ctrl+C and pointer events, a full manual exercise pass and persistent reboot remain unverified. No Bash performance comparison was performed.

### Milestone 11 USB deployment

- Updated the DIHOS USB on U: with the ARM64 and x64 release builds, dual-architecture apps, packaged scripts and ARM64 crash map. Backed up replaced files under build/usb-backups/20261229-134737. Verified 55 files by SHA-256, with 19 files updated. The ARM64 kernel matched the SAC benchmark release. Physical boot and hardware results are pending.
- The local Windows SDK lacked wchar.h. A build-only header used Clang's stddef.h with a compile-time check for two-byte wchar_t. Crash map generation cached source path resolution.

### Runnable examples

- Added six [practice scripts and a library](../../OS/System/Programs/Examples/README.txt) to the USB deployment list. The four standard host suites and the separate `node tools/test_terminal_tools.cjs --examples` check passed. The latter loads the shipped sources and simulates scoreboard input and GUI events.
- Isolated ARM64 QEMU with automated submissions and the test-only I2C bypass ran all six scripts. An injected Next signal click displayed Go with a green light. The Examples folder was copied to the DIHOS USB and all eight files were verified by SHA-256. Physical interaction remains untested.

### Remaining boundaries

- M1 uses a bounded precedence parser and typed slots. More tests are needed for source spans, long expressions and cancellation. The lifetime step limit now applies only to synchronous buffered script runs.
- M2 has typed lists and dictionaries, basic table access, defaults, standalone user calls and basic try/catch. Switch branches, multiple results packed as lists, map/filter lambdas and structured catch records work. Nested expression calls and function-level deferred shell commands work. First-class functions, full error stacks in catch records and finally blocks remain. User calls are excluded from parameter defaults and calculator input.
- M3 has bounded typed capture over existing pipes and a streaming path for file input, matching, field extraction, head, count and sum. Single-pipeline command substitution handles scalars and lists. Cooperative typed stages and yield-based generators are available for the documented subset. Typed redirection and interactive history sources now work. Nested pipelines and chains of SAC functions work, including imported functions consuming typed stdin. Shell diagnostics have separate file sinks and an explicit text merge. Typed streams log escaping failures. Arbitrary commands as typed stages and streaming merged text beyond the buffered limit remain. Long chains are still subject to the call depth, instruction and available memory limits.
- M4 has a real-valued calculator, a math prompt and scaled decimal statistics. Real-valued scientific functions and eight groups of physical and storage units work. Integer conversions cover binary, octal, decimal and hexadecimal. The fixed-point statistics parser has its own range and precision limits. M5 is deferred. M6 is underway. M7 passed the minimum demonstration. M8 has session and cold-start checks. A write-through reboot remains open. M9 passed the minimum demonstration. M10 passed the editor and grid checks. M11 passed the host and isolated boot checks. Physical hardware verification remains.

### Desktop Phase 7.2 diagnostic

`gpu ui status` now reports the selected popup filter and cumulative GPU
enlargement submissions. The ARM64 cross-build and USB verification passed.
ARM64 host tests covered the filter model, window transitions and GPU
validation. Native command output and frame timing remain to be checked.
See the [desktop tracker](../desktop-phase7.md) for details.

### Desktop Phase 7.3 diagnostic

The native 7.2 log showed blur off and 177 cumulative submissions. In 7.3
the counter resets on filter enable and disable. The ARM64 kernel built
and USB readback matched. Native 7.3 command output is pending.

### Desktop Phase 7.4 diagnostic

The native 7.3 log showed 21 GPU blur submissions. Added sampled filter and
blend results to `gpu ui status`. ARM64 model tests detected an intentionally
incorrect final pixel. The cross-build and USB readback passed. Native 7.4
pixel results are pending.

### Desktop Phase 7.5

Added session virtual desktops, window and modal moves, merge on close,
and an on-screen desktop indicator. Blur changes now persist immediately
and refresh open panels. The previous native log sampled only the off state.
The shader probe now skips cropped animations and preserves its reading on
disable. See [the Phase 7 notes](../desktop-phase7.md) for keys and checks.

ARM64 Windows window, effects and simulated blur tests passed. The standalone
ARM64 renderer model passed, including queued material changes and return to
opaque pixels. No VM was used. The AArch64 kernel cross-build and USB kernel
SHA-256 readback matched `9343902D604EFFF434D7991AD35E41CA049A6A9D16AE6F8D892441E42CE50694`.
Native Phase 7.5 boot, sustained blur, focus, and desktop switching remain
unverified. Saved window bounds and always-on-top are pending.

### Desktop Phase 7.6

Added per-app floating bounds for five native apps and Win+Ctrl+T for
always-on-top. Removed detail page summaries and recorded the Settings
design choice in the [desktop notes](../desktop-phase7.md).

ARM64 Windows window, effects and simulated blur checks passed. The window
fixture covered focus beneath a pin, modal pinning, popup order, delayed
writes, read-only retry and fallback after corruption. The AArch64 build
and USB kernel readback matched `F9410053C455DF45B213DB61F57C8046756DE6B8B4093E987781E50572F8DC57`.
No VM was used. Native 7.6 layout, keyboard focus and persistence across
boots still need checking. The user confirmed opaque popups on 7.5.

### Desktop Phase 8 native test build

Implemented a shared desktop grid backed by files, saved shortcut and icon
placement, selection and group dragging, context menus, Recycle Bin, dock
pin ordering, previews and app actions. See the [Phase 8 test guide](../desktop-phase8.md)
for scope, limits, artwork paths and remaining features.

ARM64 Windows grid and pointer fixtures passed, including collision
rejection, layout checksums, Ctrl and rectangle selection, folder and bin
drops, simulated duplicate-safe restore and pin reorder. The existing
window, effects, simulated blur and standalone renderer checks passed.
The AArch64 build and SanDisk kernel readback matched
`C4A920EA3B1FEA6CD2116AEB1C0A40A7E8F414256E1E1520533BDD024906A2F5`.
Only the kernel was deployed. No VM or native boot was run. Native file
operations, visual behaviour and reboot persistence remain unverified.

### Desktop Phase 8.1

Recycle Bin now opens in Files with Restore and confirmed permanent deletion.
Removed the alternate desktop view. Renamed the existing SanDisk folder
in place to `U:\Recycle Bin`, verified its item count and created the missing
`Images\Desktop` artwork folder. ARM64 Windows grid and pointer fixtures
passed, including case-insensitive bin path checks and simulated duplicate
restore handling. AArch64 build and USB kernel readback matched
`495647368D758DF32F04F9F336971EF729222C9D90AE3C2C521C2125A8D36BAC`.
Native boot, toolbar behaviour, refresh and restoration remain unverified.

## Desktop 8.2 and Phase 9 search and clipboard

Added [dock auto-hide, slideshows and recent items](../desktop-phase8.md)
and [desktop search and clipboard history](../desktop-phase9.md).
Desktop calculations reuse the SAC parser with a numeric character filter.

All eight Windows ARM64 host checks passed (clipboard, find, dock, window,
grid, pointer, effects and blur). Find uses simulated directories and tests
cancellation, limits and recent paths. These checks do not exercise the
live parser, USB I/O, graphical focus or hardware compositing.

The ARM64-only kernel build linked as EM_AARCH64. The SanDisk USB kernel
matched the local ELF after copying, SHA-256
`2340775A222375091A797461AD42EE13FF7142AABEEB8C58C56B2C1AA9F7049B`.
Native boot and interaction checks are pending. Popup transparency remains open.

## Phase 9 notifications and Notes drops

Added [Win+N, dock badges, SACX notify and text drops](../desktop-phase9.md).
The SACX guard generator check passed. SDK and kernel API tables match.
All nine ARM64 Windows host checks passed. The new alerts test covers
per-app limits, eviction, read state, copied paths and drop filtering.
The pointer test uses a simulated Notes target for preview, release and
Escape. It does not exercise actual editor loading or app focus.

The ARM64-only build linked as EM_AARCH64. The USB kernel matched the
local build after copying, SHA-256
`5E6F1AEE0940D48D3372143BD50001C8778933215E79962F3AA9CED8285C44B0`.
Native boot, SACX delivery, badge rendering, Files row dragging and Notes
unsaved-edit handling await hardware verification.

## Phase 9 shared controls and Phase 10 capture

Added [shared lists and dialog controls](../desktop-phase9.md#shared-controls)
and [system screenshot saving](../desktop-phase10.md). Future Files and
Notes replacements should reuse the desktop controls independently.

All 14 Windows ARM64 host checks passed with `tools/test_desktop_arm64.ps1`.
The controls check simulates input and clipping by another window. Capture
uses the production PNG encoder with simulated storage and checks pixel
bytes, collisions, read-only media, failed writes, crop bounds and cancel.
The ARM64-only build linked as EM_AARCH64 in
`build/DIHOS-PHASE10-CAPTURE-AA64.ELF`, SHA-256
`3E8D09C6D0DEEBCBA3AD2B202E00B83A1EF54261636A11BC0ED6142C6160362F`.
Deployed to the SanDisk USB and verified the kernel SHA-256 against the
local build. No live boot, real capture or overwrite dialog test yet.

## Phase 10 file associations

Added [Open With, saved defaults and optional package metadata](../desktop-phase10.md#open-with-and-default-apps)
to the shared desktop shell. All 15 Windows ARM64 host checks passed.
The handler test uses simulated storage and launch targets for extension
matching, suggestion order, one-time choices, missing packages, read-only
storage, interrupted writes, damaged records and reset.

The ARM64-only kernel linked as EM_AARCH64. The deployed SanDisk kernel
matched `build/DIHOS-PHASE10-APPS-AA64.ELF`, SHA-256
`057F1F5C68461E6E9CD6824B8F1C6E064B2EBE5A37F18F319AB903EC877D1F97`.
Live boot, package argument handling and default persistence across reboot
remain unverified. Package permissions are outside this metadata pass.

## Phase 10 embedded SACX resources

[Embedded resources](../desktop-phase10.md#embedded-arm64-resources) add
optional app metadata, icons and read-only app data. Icon enlargement uses
point sampling. All 15 Windows ARM64 desktop checks passed, plus the ARM64
package reader check against the built demo. Verified the unchanged native
slice, outer CRC and generated API guards. The ARM64 kernel and Resource
Demo were copied to the SanDisk USB and verified by SHA-256.

- Kernel `941B1482794401998E78A738C71E16E903EA6F9BC20A63048036D8CF68F1C789`
- Demo `59BE220865B72F0C4E0DC27EB0CAEBE40658433048FAF8F18C211BF46F8E9E88`

Native boot, on-screen sampling and app notification delivery remain untested.

### Phase 10 desktop view and effects

Added independent corners and shadows, themed desktop selection, integer
icon scaling, and the View menu. Appearance v12 migrates Performance and
icon layout v2 reads v1. All 15 Windows ARM64 desktop fixtures passed,
including migration, hidden input, sorting and 1×–12× sampling checks.
Kernel-only build verified as EM_AARCH64. Copied only the kernel to U:
and verified SHA-256
`4DF03E7203398FC13D6022CAD6FE5838689F8D8835B0D53866E68FC58F8F55F8`.
Native rendering, layout persistence and migration on hardware remain
untested. See [desktop test steps](../desktop-phase10.md#desktop-view-and-visual-effects).

### Phase 11 startup apps and desktop keyboard navigation

Opt-in startup for up to six catalog apps, one-boot Shift bypass, Settings
and desktop menu management, keyboard selection, moves and menu navigation.
The 15 Windows ARM64 desktop checks passed, including startup record
validation, removal, capacity, sparse navigation and blocked group moves.
The kernel-only build reports EM_AARCH64. Backed up the previous USB kernel
locally and verified the new U: kernel against SHA-256
`2BD3FCC79AD8D47CEC77306C62B171EA0CDA9EA7AB24CFF9B0C33C9DFB5DC593`.
Boot timing, focus, actual app launches and saved changes need the
[native test pass](../desktop-phase11.md). Accounts, session isolation,
locking and power services remain open.

### Phase 11 session and storage build

Added named preference profiles, a session PIN, restart-based sign-out,
native power requests and USB flush, bulk transfer polling and alignment,
FAT read coalescing, indexed bitmap emoji and WebCore timing. See the
[native checks and limitations](../desktop-phase11.md#profiles-lock-and-power).
All 18 Windows ARM64 desktop checks passed. The 100 MiB loader model
passed with a temporary ARM64 CRT harness because SDK headers were absent.
Host Windows read Emoji.ttf in 2.548 seconds with normal caching. DIHOS
speed, controller stability, screen privacy and power remain unverified.
Kernel-only ELF confirmed AArch64. Verified the USB kernel SHA-256
`4C0C2DD1CA39E9A580A02D9507C8C3C96BC1BED9F785C8E53925AEA8D73FDF0A`.
Previous kernel saved as `build/DIHOS-PHASE11-PRIOR-AA64.ELF`.

### Phase 11 power menu and display handoff

The user reported a large native speedup and an apparent freeze when
opening Profiles & power. The prior USB log confirmed DPU-owned scanout.
Moved the menu and confirmation into desktop popups. Exclusive screens
now drain pending GPU work and restore firmware scanout after drawing.
All 19 Windows ARM64 desktop checks passed, including a simulated frame
handoff, PIN flow, cancellation and power guards. ELF confirmed AArch64.
Backed up the prior kernel to `build/DIHOS-PHASE11-FAST-BACKUP-AA64.ELF`.
Verified U: kernel SHA-256
`99B106ABC0E8C5CD7BD1ECBBE3A526BD2E6A8BE94C1A6522C33C8C2EC1BAD986`.
Native menu input, display transitions and actual power actions remain
untested on this revision.

### Phase 11 local profiles and passwords

Added native USB sign-in, password-based lock, profile creation, rename
and removal with preserved settings paths. Legacy profiles retain their
names and remain passwordless until explicitly enrolled. Password
derivation uses the bundled Mbed TLS PBKDF2-HMAC-SHA256 implementation,
600,000 rounds and 16 bytes of kernel entropy per salt. FAT32 files are
still shared. No password recovery, disk encryption or app isolation.

All 19 Windows ARM64 desktop fixtures passed including simulated profile
selection, password change, failed commit rollback and removal. A separate
ARM64 password test checked the pinned library against an independent .NET
vector, incorrect input and entropy failure. Kernel-only ELF verified as
AArch64. Backed up the previous kernel and verified U: SHA-256
`DA43A89D142799D1440635EFCB6043C69DC22CAC2023B4FE198D27EBEA1D385E`.
Native input, boot migration, lock and visual checks remain open.
See [Phase 11 testing](../desktop-phase11.md#profiles-lock-and-power).

### Phase 11 session controls

Removed the separate session artwork and pointer. The exclusive CPU frame
uses the desktop button style resolver, rectangle renderer, scale and theme.
The keyboard-only boot picker uses defaults. Runtime screens draw the
loaded mouse image without rendering other desktop objects.

All 19 Windows ARM64 desktop fixtures and the separate password check
passed. The session fixture checks cursor and button calls, including no
cursor at boot. Kernel-only build verified as AArch64. Native boot,
appearance, cursor alignment and input still need hardware verification.
Backed up the previous kernel and verified the installed U: kernel SHA-256
`1729BB9473B67B4E1879684A911C2FAE926963CE7926971977296896B57D4A89`.

### Phase 11 shared UI icons and corner defaults

New and reset profiles use square corners. Saved preferences remain intact.
The [UI icon pack](../ui-icons.md) defines 52 optional 16×16 BMPs for
desktop controls and SACX apps. Notes is unchanged. The SDK helper uses
the existing ABI. App icons stay 32×32.

All 20 Windows ARM64 desktop fixtures passed, including mocked image
loading, text fallback, menu reuse, nearest scaling, SDK transparency
and the corner toggle. The SDK header passed an ARM64 C syntax check.
Verified AArch64 ELF and backed up the previous kernel. Verified the
USB checklist and kernel SHA-256
`2445FD0FD0E0A19364CF8C573AB2D8AAD7468CFE42B699C03DA528EE93664817`.
Native boot, artwork placement and live SACX loading remain untested.

### Phase 11 session exit and fractional icon scaling

Win+X then U selects a destination for restart-based switching. The boot
picker consumes an account ID and generation hint and still requires
sign-in. Terminal history, settings and startup scripts follow the stable
profile prefix. Session exit checks open work, flushes pending history
and warns about active jobs and apps. Lock consumes desktop shortcuts.

Desktop, dock and UI icons use nearest sampling at integer multiples.
Fractional enlargement uses alpha-weighted edge coverage in the existing
scaled-image cache shared with GPU capture. SACX can opt in with
`SACX_GFX_IMAGE_SAMPLE_SHARP`. No shader or runtime replacement.

All 20 Windows ARM64 desktop fixtures and the password check passed.
The Terminal save harness passed ARM64 syntax checking only. Verified
the AArch64 kernel and USB SHA-256
`2EEF480F111448F388423D7B33F181A267ADB9AD950E370A7ACA094C4021A5C1`.
The [native exit check](../desktop-phase11.md#native-session-exit-check)
is outstanding, including two-account startup, lock, clipboard and
notification isolation, actual firmware reset and icon rendering.
Switching does not suspend sessions. Third-party apps have no general
unsaved-document query. The shared USB and diagnostic log remain plaintext.

### Phase 12 desktop appearance

Added the [accent picker and desktop styling](../desktop-phase12.md),
separate desktop and taskbar artwork caches and larger shared UI icons.
All 21 Windows ARM64 desktop checks passed, including icon lookup,
fallbacks, sizing and accent handling. The ARM64-only kernel build
reported EM_AARCH64. Backed up the previous kernel locally as
`build/DIHOS-PHASE11-SESSION-BACKUP-AA64.ELF`. Verified the new USB
kernel by SHA-256 after copying to `U:\OS\aa64\KERNEL.ELF`:
`7752682BD2EC3FE5E26D4B043531C9B1BE5CC8845631BC72419E2464EB49D45E`.
Native boot, artwork fit, profile persistence and settled dock and popup
glass still need hardware verification.

### Phase 12.1 popup composition

Phase 12 on hardware blurred the dock but left popups solid. Routed topmost
glass panels through the dock overlay path. All 21 Windows ARM64 checks
passed, including new stacking cases. Built EM_AARCH64, saved the Phase 12
kernel in `build/DIHOS-PHASE12-BACKUP-AA64.ELF` and verified the USB kernel
SHA-256 `91845D17738180AD1FEDF993931F85F9D7E1C7447C0C4809D8EA953EB95DFCEE`.
The user confirmed popup blur works on native hardware with Phase 12.1.
[Performance checks](../desktop-phase12.md) remain open.

### Phase 13 shared controls, first pass

[Window controls](../desktop-phase13.md) now include minimise and adaptive
glyph contrast. The legacy SACX visibility query keeps minimised apps open.
All 21 Windows ARM64 checks passed, including modal and popup exclusions,
switcher restore and colour checks. Built EM_AARCH64 and verified the USB
kernel SHA-256 `204772FA33EC4982370457D9F05F734A16548778CDEC00719D90421AE5693290`.
The Phase 12.1 backup is `build/DIHOS-PHASE12-1-BACKUP-AA64.ELF`.
Native pointer, theme transition and SACX restore checks remain open.
Security changes and app migrations are deferred while desktop work continues.

### Phase 13.1 Settings controls

[Shared controls and scrolling](../desktop-phase13.md) now cover Dock,
Visual effects, Mouse and the clock. Pointer speed supports 25–500%.
All 21 Windows ARM64 desktop checks passed, including range endpoints,
preference bounds, checkbox and switch geometry, list clipping coordinates,
wheel reversal, reduced motion and choice navigation. Built EM_AARCH64.
Backed up Phase 13 in `build/DIHOS-PHASE13-BACKUP-AA64.ELF` and verified
the U: kernel SHA-256 `A9C158CABDB8AA0C774FE1597B784D8B24585C8FCC5DCD24765022EF907A16AE`.
Native boot, pointer feel, dropdown dismissal, scrolling and persistence
still need hardware checks.

### Phase 13.2 pixel scrolling and Settings

[Phase 13.2](../desktop-phase13.md) replaces row-based wheel transitions
in the launcher and Settings, adds navigation history and extends shared
controls to Dimensions, wallpaper and app overrides. All 21 Windows ARM64
checks passed, including partial row offsets, scrollbar drag, direction
changes and history branching. Built EM_AARCH64. Backed up Phase 13.1 to
`build/DIHOS-PHASE13-1-BACKUP-AA64.ELF` and verified U: kernel SHA-256
`B409D692C9E2AD6A95DEB03F177578B97F3DD7130B5CA344C30CA308D292E966`.
Native scrolling feel, pointer selection, history and settings previews
remain unverified.

### Phase 13.3 full-screen Win+X

The [power menu](../desktop-phase13.md) uses the exclusive session screen
when opened by Win+X. Quick Settings retains its anchored popup. All 21
Windows ARM64 checks passed, including simulated cancellation, return to
desktop and confirmation delay. Built EM_AARCH64. Saved Phase 13.2 in
`build/DIHOS-PHASE13-2-BACKUP-AA64.ELF` and verified U: kernel SHA-256
`C6D1DD6E583EC2208F1DBDDD0F9056B76327D4686D47382343A1BFA10ACBA079`.
Native appearance, pointer movement and desktop restoration remain open.

### Phase 13.4 trackpad precision

Native feedback reported steps in Apps and Settings, including thumb drags.
[Fractional input](../desktop-phase13.md) now feeds both paths. All 21 Windows
ARM64 checks passed, including simulated fine contact and relative reports,
tick crossings and high-sensitivity drags. Built EM_AARCH64. Backed up
Phase 13.3 in `build/DIHOS-PHASE13-3-BACKUP-AA64.ELF` and verified the USB
kernel SHA-256 `344CF9A4428B3E869E9E5F0EC5B8F5DF84232533489228A282373C07B20B7C47`.
Actual report resolution and scrolling feel need native testing.

### Phase 13.5 mouse preferences

[Mouse & scrolling](../desktop-phase13.md) adds independent scroll speed,
animation and mouse reset. All 21 Windows ARM64 checks passed, including
fractional movement, gain changes during thumb drags and preference validation.
Built EM_AARCH64, verified the prior kernel in
`build/DIHOS-PHASE13-4-BACKUP-AA64.ELF` and verified USB kernel SHA-256
`46BC3392090903CF302D2E3409E82644CC3608D4013B2A93FF2900A4DFDDF1E9`.
Native trackpad feel, preview rollback and persistence still need a boot test.

### Phase 14 desktop multitasking

[Task view and snapping](../desktop-phase14.md) add desktop management,
drag-to-move, three-contact swipes, Snap Assist, paired resizing and
placement for primary SACX windows. All 22 Windows ARM64 checks passed.
The new overview check drives production input with simulated windows
and hit rectangles. The window check covers split limits, replacing a
partner, assist selection and synthetic swipe contacts.

Built EM_AARCH64 and verified the previous kernel in
`build/DIHOS-PHASE13-5-BACKUP-AA64.ELF`. Verified USB kernel SHA-256
`AB09C072D326BE0FA093CDCEF1F79774398158C31DBBFC0AC3363F72DF999B65`.
Native boot, thumbnail rendering, physical contact reports and SACX
relaunch behaviour remain unverified.

### Phase 15 shared controls, first pass

[Desktop controls](../desktop-phase15.md) covers icon sizing, popup
alignment, menu navigation, dock tooltips and progress indicators.
All 22 Windows ARM64 checks passed, including icon geometry, work-area
bounds on all dock edges, type-ahead, hover timing and progress widths.
Built EM_AARCH64 and verified the Phase 14 backup at
`build/DIHOS-PHASE14-BACKUP-AA64.ELF`. Verified USB kernel SHA-256
`F899C1C9E40728DF9FA47E9823AD8B8A39D7E71163F38BAF7AA84BB7E472680A`.
Native boot, visual alignment and physical input remain unverified.

### Phase 15.1 shared tabs and history controls

[Launcher and notification tabs](../desktop-phase15.md) add filtered
notification actions and a shared confirmation for clearing history.
All 22 Windows ARM64 checks passed, including filtered action indices,
tab spacing and cancellation on revision changes. Built EM_AARCH64 and
verified the previous kernel in `build/DIHOS-PHASE15-BACKUP-AA64.ELF`.
Verified USB kernel SHA-256
`4E4656A67BDC92D36B5DDF8AE121446930B7ADE58B0CF760006E4B5C45BCEC24`.
Native boot, tab layout, focus and pointer interaction remain unverified.

### Phase 15.2 shared file picker and drop routing

[Picker and drop changes](../desktop-phase15.md) connect Settings, the
launcher and SACX dialog calls to the shared picker. All 23 Windows ARM64
checks passed, including filter and path cases and simulated pointer
delivery with a launcher modal. Built EM_AARCH64. Verified the Phase 15.1
backup at `build/DIHOS-PHASE15-1-BACKUP-AA64.ELF` and USB kernel SHA-256
`65C9800A96E76266978962AE29E5E18E7A59499232591EAB6E7A83DE41041F37`.
Native boot, picker focus, overwrite cancellation and Settings previews
remain unverified. Direct drops onto arbitrary SACX windows remain open.

### Phase 15.3 shared window drops

[SACX window drops](../desktop-phase15.md) are opt-in. Dihcasso uses
the new calls for images and projects. Generated API guards passed
their consistency check. All 24 Windows ARM64 host checks passed,
including queue order, filtering, capacity and window hit testing.
Built the EM_AARCH64 kernel and ARM64-only Dihcasso package. Backed up
the previous kernel and both app copies under `build/` and verified
USB SHA-256 after deployment.

- Kernel `34EEB9060B49ECB18CF2BC4BA3E4AA396D9371EE63AF6F4DF5A721866A788F68`
- Dihcasso and Image Viewer `D81ADC633F5B47748DCD91D73264B69336C0FBD5CABC32DB4F34973B18F4F9B7`

Copied and verified 30 BMPs in `OS/System/Images` against the USB.
Native boot and end-to-end drops with unsaved tabs await hardware testing.

### Phase 15 Find icons

Added file and folder artwork to Find and separate small and desktop
app fallbacks. Verified the two new 16×16 BMPs against USB, bringing
the local collection to 32. All 24 Windows ARM64 checks passed including
fallback precedence. Built EM_AARCH64 and verified USB kernel SHA-256
`F53D4C17D1BD5A6B7A049B579786BC1C788814868B3391254288F76FC8D8AF50`.
Native Find layout and the future 32×32 artwork remain untested.

### Phase 15 Settings and Windows icons

Find uses the Settings icon for page results. Windows uses the owner's
app icon or the small window fallback. All 24 Windows ARM64 host checks
passed, including both Settings label variants. Built EM_AARCH64 and
verified USB kernel SHA-256
`26BCDC0766B690200926327FB00D390FBBCA7D627C3A360315617FC93D40E2B6`.
Native tab switching, filtering and modal icons still need a visual check.

### Phase 15 release checks

Find suppresses app, file, folder and Settings prefixes when artwork is
available. F5 and F6 adjust desktop dimming in software. The staged source
built an EM_AARCH64 kernel in a separate directory and passed all 25
Windows ARM64 desktop checks. All 32 desktop, taskbar and UI BMPs are
included. The final label and dimming changes await a native boot test.

## Outstanding work

Resolve the [open questions](master-plan.md#open-questions) as their milestones approach. Measure baseline resource use and filesystem latency before setting budgets. Check for unrelated workspace edits before changing files.
