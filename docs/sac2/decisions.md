# SAC 2.0 decision log

These choices came from the planning conversation. See the [master plan](master-plan.md) for the proposed delivery order. Record future changes here with their reason and affected behaviour.

## Agreed choices

| Decision | Reason and consequence |
| --- | --- |
| Plan the whole overhaul and deliver in milestones | Shared language, pipeline and editor rules need one design. Each step should be independently testable. |
| Keep Shell And Code in one prompt | Commands retain bare arguments and the current directory. Programming uses expressions. No separate SAC prompt is required. |
| Require quoted string literals in expressions | A misspelled identifier must raise an error instead of silently becoming text. |
| Remove legacy dollar references in expressions | Use `x` in code and `$x` or `${x + 1}` in shell arguments and strings. Migrate bundled examples and report old syntax clearly. |
| Dynamic typing with optional declarations | Short scripts stay concise. Explicit annotations enforce contracts where needed. |
| Allow both function and shell invocation | A user function can also act as a discoverable command and participate in pipelines. |
| Use typed incremental streams | Preserve structured results and permit early termination. Support generators, custom stages and lambdas. |
| Capture by declared result shape | An empty or one-row table stays a table. A stream of strings captures as a list regardless of length. |
| Stop scripts on unhandled failures | A failed backup must not fall through to a removal command. Keep the interactive prompt available. |
| Make `math` a command family | Replace `numbers` as the public interface. Keep scientific calculation and statistics. Defer advanced mathematics and computer algebra at the user’s request. |
| Share mathematical values and operations | Native SAC expressions, commands and the interactive calculator should agree. Use the same real-number functions, constants, angle units and domain checks. |
| Persist profiles, history and saved settings | Ordinary variables, functions, imports and captured tables expire with the session unless recreated. |
| Require explicit job detachment | Closing a terminal cancels owned jobs. Detached jobs may reconnect during the same boot. |
| Support built-in and user-defined subshells | Both use contextual help, editing, history and completion. Avoid command dumps on entry. |

## Proposals still subject to design review

Exact command spellings, type names, profile location, mathematical simplification rules, individual management tools and resource budgets are working proposals. The [architecture](architecture.md) describes a modular migration path. No full userspace port, automatic deployment or new account system has been agreed.
