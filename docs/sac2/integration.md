# SAC practice and hardware checks

## Practice route

1. At the main prompt, run `system help files list` and `files list /`. Press F3, type `OS`, then press Enter to copy a matching row. Escape leaves the search without copying.
2. Press Ctrl+Enter to start a draft. Enter the three lines below. Run with Ctrl+Enter. Expect `21`. Press Ctrl+R and recall the full draft. Select `6`, replace it with `10`, then undo and redo. Run again for `55`.

```text
stream range 1 to 6 |
    math sum -> total
system echo $total
```

3. Follow the [fruit exercise](../terminal.md#level-3-practice). Check for five lines, three fruit names, four unique rows and a sum of 20.
4. Run `system run /OS/System/Programs/sac2_example.sac`. Find the outputs `15`, `81` and `120`. Inspect the [source](../../OS/System/Programs/sac2_example.sac) and explain why the generator stops.
5. Run `system run /OS/System/Programs/inventory.sac`. Enter `add apple 3` and `add banana 2`. Open `reports`, enter `total` and `count`, then `quit` twice. Expect five units across two deliveries.
6. Open a new inline draft and paste the GUI exercise below. Click the button to update the label. Close the window and check the original prompt returns. Repeat and press Ctrl+C during the wait. Then run `system run /OS/System/Programs/gui_playground.sac` and try both screens.

```text
include gui
gui:window win 90 120 340 160 "Practice"
gui:label message $win 12 16 "Ready"
gui:button ok $win 50 16 120 32 "Update"
while true
    gui:wait $win -> event
    if event == "close"
        break
    end
    if event == "click:$ok"
        gui:set $message "Updated"
    end
end
gui:close $win
```

## Host and device measurements

Run `node tools/test_terminal_tools.cjs` for correctness. Run `node tools/test_terminal_tools.cjs --bench` separately for timing. Save `build/sac_bench.wasm` under a different filename before changing the runtime. Use `node tools/test_terminal_tools.cjs --bench --compare build/sac_bench_before.wasm` to alternate the baseline and current modules. Use the same benchmark version in both builds.

The host harness runs three warmups and reports the median of nine runs per case. It measures a fresh shell session, script loading, execution and assertions through Node and WebAssembly. The device clock is stubbed in this harness. For desktop scheduling and hardware timings, use the [on-device instructions](../terminal.md#benchmark-sac-on-your-hardware). Neither test measures Bash.

| Build and hardware | Branches (ms) | Calls (ms) | Stream (ms) |
| --- | ---: | ---: | ---: |
| Baseline | | | |
| Candidate | | | |

## ARM64 USB checklist

- Confirm `U:` is the intended DihOS volume. Back up the existing boot files, programs, user documents and terminal settings. The deployment script overwrites boot and runtime files.
- For a local kernel build only, use `.\build.ps1 -ProjectRoot . -ArmOnly -KernelOnly -KernelAa64Out build\sac2-aa64.elf`. Check the output and host tests first.
- For an intentional full refresh of an existing DihOS USB, use `.\build.ps1 -ProjectRoot . -ArmOnly -DeployUsb`. Confirm the kernel, Dite, `sac_bench.sac` and the other examples are on the target. Safely eject before booting. Use the release kernel for measurements.
- Verify the prompt, typing, completion, Dite save and reopen, GUI close and cancellation. Run the benchmark. Test profile and history persistence after a reboot on writable storage.
- Run `test run` only on a disposable test volume. It creates and removes `/ShellTests`. The fixture stops if that directory already exists.
- Keep the backup until boot, keyboard, file reads and writes, and shutdown work. Record the device, build and any failures separately from the QEMU results.
