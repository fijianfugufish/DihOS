# DihOS terminal and SAC 2.0 master plan

Make the DihOS prompt a single place to run commands, write programs, analyse data and do mathematics. Keep the inline ASCII grid, the current directory in view and DihOS's own command vocabulary. Bash is a capability reference. Linux compatibility and Linux aliases are outside the goal.

This is the planning brief for the full overhaul. Implementation was approved and has started. The [decision log](decisions.md) identifies settled choices. The milestones describe the proposed delivery plan. See the [progress tracker](progress.md) for actual work and the [terminal guide](../terminal.md) for today's interface.

## What a session should feel like

A script can select a column, calculate a result and reuse it without parsing a printed table. With the five fruit rows from the terminal guide, this pipeline prints `Total: 20`.

```text
files read projects/data.txt | text field field=2 delim=space | math sum -> total
system echo "Total: $total"
```

The same engine should support `let area = pi * radius^2`, `math eval "pi * radius^2"` and interactive calculations in `math`. Help, completion and Dite should explain the same rules.

## In scope and delivery order

Each milestone includes tests and documentation. Keep a working build between steps. Start with a narrow end-to-end example before expanding each subsystem. The [architecture](architecture.md) covers dependencies and migration. The [language specification](language-spec.md) and [command reference](command-reference.md) give examples.

### 1. SAC language engine

Parse shell commands and programming expressions in context. Add precedence, grouping, short-circuit logic, compound assignments, interpolation, scoped variables, constants and optional type annotations. Track source spans and bound runtime memory.

**Check** that ordinary commands still accept bare arguments, expression strings require quotes and obsolete dollar references have precise diagnostics.

### 2. Functions, collections and errors

Introduce real lists, dictionaries and tables. Support function and command calls, default and typed parameters, multiple returns, lambdas, imports and namespaces. Add switch branches, structured errors, cleanup and stack traces. Stop scripts on unhandled failures.

**Check** that functions agree across both calling styles and cleanup occurs on return, failure and interruption.

### 3. Typed streaming pipelines

Connect commands with incremental streams, generators, typed capture, substitution, history references and separate error output. Support input and output redirection. Keep types predictable even for empty results.

**Check** early cancellation on a large input, table schema preservation and unchanged capture targets on failure.

### 4. Scientific mathematics

Unify statistics and calculation under `math`. Share real-number arithmetic, scientific functions, conversions, constants and descriptive statistics across SAC, commands and a calculator prompt.

**Check** precision, decimal pipelines, domain errors and matching answers across all three interfaces.

### 5. Advanced mathematics and computer algebra (deferred)

Skip this milestone for the current release and proceed directly from scientific mathematics to the command ecosystem. Exact fractions, complex arithmetic, symbolic manipulation, matrices, calculus and plotting can be reconsidered later.

### 6. Command ecosystem

Expand file, text, string, collection, table, stream, archive and structured data operations. Add recursive patterns, CSV and JSON, clearer failures and discoverable help. Preserve path protection.

**Check** the fruit exercises, batch path safety and typed round trips across commands.

### 7. Multitasking and jobs

Support background pipelines, pause, resume, input, output, attachment, detachment, cancellation, async tasks and waiting. Replace the fixed lifetime instruction ceiling with cooperative execution and resource limits.

**Check** that the desktop stays responsive during long runs and only explicitly detached jobs survive terminal closure.

### 8. Profiles and environments

Persist profiles, history and explicitly saved settings. Add command search paths, inherited exports and custom prompts. Recreate profile definitions on startup. Ordinary session state expires on close.

**Check** fresh sessions, reboot behaviour and recovery from a failed profile.

### 9. Extensible subshells

Give built-in tools and SAC-defined shells shared history, contextual completion, validation, help and quiet entry. Include debugging, data tools and system management. See the [subshell inventory](command-reference.md#interactive-environments).

**Check** nested prompt return, command visibility and a user-defined inventory shell.

### 10. Terminal and Dite

Keep the prompt inline and the caret between cells. Add navigable completion, signature hints, inline diagnostics, table interaction, multiline pipelines, undo and redo, selection, folding and shared editing rules. Preserve sticky table headers, grid colours and plain-text copying.

**Check** resizing, keyboard controls, multiline history, responsive path hints and returning from an app to the original transcript.

### 11. Migration and integration

Finish migrating bundled scripts, libraries, GUI examples, tests, guides, completion and highlighting. Replace obsolete statistics spellings. Publish practice exercises from basic commands through app development. Test the ARM64 build, boot, responsiveness, memory and file operations. Prepare a USB deployment checklist.

**Check** a clean boot, a saved and inline GUI program, cancellation, the end-to-end exercises and documented limitations. Record build, boot and deployment separately.

## Open questions

- Which command names win collisions between built-ins, profile functions and programs? How should a detached job waiting for input reconnect?
- What memory, history and calculation budgets fit the target hardware? Measure before fixing limits.
- What is the smallest useful scope for each new management subshell? The inventory is a proposal, not a claim that the OS already exposes each operation.
