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

## Outstanding work

Resolve the [open questions](master-plan.md#open-questions) as their milestones approach. Measure baseline resource use and filesystem latency before setting budgets. Check for unrelated workspace edits before changing files.
