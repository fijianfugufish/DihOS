# SAC 2.0 architecture

This is the proposed implementation path for the [master plan](master-plan.md). It separates language behaviour from OS services so host tests can exercise the same logic as DihOS.

## Current integration points

| Source | What to inspect |
| --- | --- |
| [Shell types and limits](../../kernel/include/shell/dihos_shell.h) | Fixed variable slots, session buffers, runner state and OS callbacks |
| [Shell dispatch](../../kernel/shell/dihos_shell.c) | Command metadata, tokenisation, pipelines, redirection and help |
| [Script interpreter](../../kernel/shell/dihos_script.c) | Expansion, flow control, functions, input, status and execution budgets |
| [Streaming path](../../kernel/shell/dihos_shell_stream.inc) | Existing chunked file processing for selected filters |
| [Statistics](../../kernel/shell/dihos_shell_text_stats.inc) | Integer inputs, precision and existing result formatting |
| [Jobs](../../kernel/shell/dihos_shell_script_jobs.inc) | Four script slots, independent runners and retained output. [Copy jobs and shared controls](../../kernel/shell/dihos_shell_tools.inc) use numeric session IDs for ownership. Zero denotes detached jobs. |
| [GUI binding](../../kernel/shell/dihos_script_gui.inc) and [desktop backend](../../kernel/terminal/terminal_script_gui.inc) | Run-owned handles, waits and window events |
| [Dite](../../sdk/sacx/apps/terminal_tools/dite_edit.inc) | Editing, keyboard modes and SAC support |

At planning time most pipelines use two 2 MiB capture buffers. Selected file pipelines already operate in chunks. The interpreter has a lifetime limit of 80,000 instructions. Current script variables use fixed string storage. Recheck these observations against the implementation branch before sizing replacements.

## Proposed module boundaries

```text
Prompt, Dite, scripts and interactive tools
             |
       Shared lexer and parser  <---- Command and type registry
             |                                |
       Execution and scopes             Help and completion
             |
       Typed values and streams
             |
       Commands, SAC functions, math and GUI bindings
             |
       OS adapters for files, tasks, time, display and input
```

1. **Syntax.** Preserve source spans and quoted regions. Parse command arguments separately from expressions. Allow incomplete input for editor suggestions. Never perform a command during completion.
2. **Runtime.** Keep bindings in lexical scopes. Share immutable values where useful. Define ownership for collections, closures, tables and symbols. Bound nesting, allocation and execution work. Test cyclic references before selecting a lifetime strategy.
3. **Registry.** Describe each callable's name, allowed contexts, parameters, result shape, help and completion. Use the same entry for function and command binding. Treat context restrictions as execution checks too.
4. **Streams.** Carry typed values, schema, end-of-stream and failure separately. Let downstream demand control production. Bound queued values and propagate cancellation upstream. Sorting and aggregation may need extra storage. Document limits or spill safely.
5. **Math.** Share evaluation and domain checks across all entry points. Use integer and real values for scientific calculation and statistics. Check ranges and precision before converting values.
6. **OS services.** Retain the kernel integration initially. Keep hardware, storage and GUI calls behind interfaces. A future userspace move requires its own review of available APIs and isolation.

## Walkthrough of a pipeline

```text
files read projects/data.txt | text field field=2 delim=space | math sum -> total
```

The reader supplies bounded chunks. The text stage carries unfinished lines across chunk boundaries and emits field strings. The numeric stage validates each value and accumulates the result. On success the runtime binds `total` once. On failure it closes the reader, names the failing stage and leaves the old binding unchanged. A consumer such as `text head` may finish early without turning successful termination into a read error.

Retain typed history within a separate budget. Keep echoed commands out of replay. Define what happens to evicted output and mixed schemas before implementing `^^`. Do not serialise live GUI handles into persistent history.

## Ownership and scheduling

| Owner | State and cleanup |
| --- | --- |
| Terminal | Drafts, transcript, interactive variables, function definitions, current directory, attached jobs and tables |
| Run | Imports, call frames, temporary streams, GUI handles and pending input or window events |
| Job manager | Job IDs, task state, bounded output and detached runtimes independent of closed terminals |
| Persistent store | Profile, command history and explicitly saved settings |

Yield at bounded intervals, including inside expensive commands. A waiting job must retain no pointers into a destroyed terminal. Cancel owned tasks before freeing their session. Preserve the existing foreground GUI restriction until a separate background-window design exists. Keep jobs that require terminal resources attached or reject detachment with a clear reason.

The primary terminal loads [alternating storage records](../../kernel/terminal/terminal_store.inc) and manages [session startup and teardown](../../kernel/terminal/terminal_session.inc). The opt-in `/Documents/Terminal/profile.sac` recreates definitions at startup. Preserve path protections. Test startup failure, interrupted writes and history recovery. Detached jobs do not survive reboot.

## Migration and verification strategy

- Establish baseline tests before replacing dispatch. Bring up a small path from source to typed result under host tests. Keep the existing prompt operational while the new parser is incomplete.
- Migrate examples and editor metadata alongside syntax changes. Do not ship two permanent expression grammars. Audit `numbers`, older `text sum` and `text average` spellings, script arguments, GUI calls and command collisions.
- Introduce the stream protocol before bulk command migration. Provide cancellation and scheduling hooks from the start. Add full job management in milestone 7.
- Use minimal calculator dispatch for milestones 4 and 5, then move it onto the shared shell framework in milestone 9. Share parser metadata with Dite before the final UI pass.
- Compare time to first result, peak allocation, input latency and cancellation time on the same hardware and fixtures. Measure directory suggestions during repeated Backspace and while idle. Separate filesystem latency from terminal work.
- Record host, cross-build and live target evidence separately in the [tracker](progress.md).


### Nested prompts

Built-in prompts use a bounded stack of distinct modes. Each saved mode owns its existing row set, archive selection or watch state until restored or closed. The foreground SAC runner indexes command headers at load time, owns each prompt history and suspends on shell entry. [Prompt dispatch](../../kernel/shell/dihos_script_prompts.inc) binds user arguments to ordinary frames without evaluating user text as script source.
